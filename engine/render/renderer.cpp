#include "render/renderer.h"

#include "core/assert.h"
#include "core/log.h"
#include "core/time.h"
#include "render/debug_ui.h"
#include "render/lines.h"
#include "render/particles.h"
#include "render/passes.h"
#include "render/scene.h"
#include "render/skin.h"
#include "render/tonemap.h"
#include "render/ui_pass.h"
#include "rhi/commands.h"
#include "rhi/device.h"
#include "rhi/frames.h"
#include "rhi/swapchain.h"

#include <array>
#include <cstring>
#include <format>
#include <optional>
#include <utility>

namespace nr::render {

namespace {

constexpr VkFormat kLightFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // linear, without a limit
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
    std::unique_ptr<SkinPass> skin;
    std::unique_ptr<Particles> particles;
    std::unique_ptr<Lines> lines;
    std::unique_ptr<Tonemap> tonemap;
    std::unique_ptr<DebugUi> debug_ui;
    std::unique_ptr<UiPass> ui;

    // An image of the renderer, as big as the last frame.
    struct Owned {
        rhi::ImageHandle handle;
        Target target;
    };

    Owned light; // every view, before tone mapping
    Owned depth;
    Owned color; // what the screen shows
    Owned sun;   // the shadow of the sun, for every view (render/sun.h)
    std::optional<uint32_t> sun_texture;
    glm::uvec2 sun_extent{0};
    Owned shadows;                         // the atlas, always of the same size (render/shadows.h)
    std::optional<uint32_t> light_texture; // its index for shaders
    VkExtent2D extent{};
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT; // of light and depth
    double record_milliseconds = 0.0;

    Result<void> size_targets(VkExtent2D size, const assets::Quality& quality);
    Result<void> size_sun(glm::uvec2 size);
    Result<Owned> create_target(std::string_view name, VkExtent2D size, VkFormat format,
                                VkImageUsageFlags usage, VkSampleCountFlagBits sample_count) const;
    // Writes the frame's data where the GPU reads it.
    Result<void> prepare(const Frame& frame, VkExtent2D size);
    // Every pass, in order, until `color` has the frame.
    void record(Passes& passes, const Frame& frame);
    // Prepares and records a whole frame, and takes the time of it.
    Result<void> record_frame(VkCommandBuffer commands, Passes& passes, const Frame& frame, VkExtent2D size);
};

Result<Renderer::Impl::Owned> Renderer::Impl::create_target(std::string_view name, VkExtent2D size,
                                                            VkFormat format, VkImageUsageFlags usage,
                                                            VkSampleCountFlagBits sample_count) const {
    const Result<rhi::ImageHandle> handle = device->create_image(
        {.name = name, .extent = size, .format = format, .usage = usage, .samples = sample_count});
    if (!handle) {
        return std::unexpected(handle.error());
    }
    const rhi::Image& image = device->get(*handle);
    return Owned{.handle = *handle,
                 .target = {.image = image.image,
                            .view = image.view,
                            .aspect = static_cast<VkImageAspectFlags>(format == kDepthFormat
                                                                          ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                                          : VK_IMAGE_ASPECT_COLOR_BIT),
                            .last = {}}};
}

Result<void> Renderer::Impl::size_targets(VkExtent2D size, const assets::Quality& quality) {
    const VkSampleCountFlagBits sample_count = rhi::nearest_samples(device->sample_counts(), quality.samples);
    if (size.width == extent.width && size.height == extent.height && sample_count == samples) {
        return {};
    }
    if (static_cast<uint32_t>(sample_count) != quality.samples) {
        log::info("render", "{} samples per pixel instead of {}, which the GPU does not have",
                  static_cast<uint32_t>(sample_count), quality.samples);
    }
    if (light_texture) {
        device->unbind_texture(*light_texture);
        light_texture.reset();
    }
    for (Owned* old : {&light, &depth, &color}) {
        if (old->handle.valid()) {
            device->destroy(old->handle);
            *old = {};
        }
    }
    extent = {};

    struct Wanted {
        Owned& owned;
        const char* name;
        VkFormat format;
        VkImageUsageFlags usage;
        VkSampleCountFlagBits samples;
    };

    for (const Wanted& wanted :
         {Wanted{light, "scene_light", kLightFormat,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, sample_count},
          Wanted{depth, "scene_depth", kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                 sample_count},
          Wanted{color, "screen", kColorFormat,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                 VK_SAMPLE_COUNT_1_BIT}}) {
        Result<Owned> created = create_target(wanted.name, size, wanted.format, wanted.usage, wanted.samples);
        if (!created) {
            return std::unexpected(std::move(created).error());
        }
        wanted.owned = *created;
    }
    const Result<uint32_t> index = device->bind_texture(light.handle);
    if (!index) {
        return std::unexpected(index.error());
    }
    light_texture = *index;
    extent = size;
    samples = sample_count;
    return {};
}

Result<void> Renderer::Impl::size_sun(glm::uvec2 size) {
    if (size.x == 0 || size.y == 0 || size == sun_extent) {
        return {};
    }
    if (sun_texture) {
        device->unbind_texture(*sun_texture);
        sun_texture.reset();
        device->destroy(sun.handle);
        sun = {};
        sun_extent = {};
    }
    const Result<Owned> created = create_target(
        "sun_shadow", {.width = size.x, .height = size.y}, kDepthFormat,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT);
    if (!created) {
        return std::unexpected(created.error());
    }
    sun = *created;
    const Result<uint32_t> index = device->bind_texture(sun.handle);
    if (!index) {
        return std::unexpected(index.error());
    }
    sun_texture = *index;
    sun_extent = size;
    scene->use_sun_atlas(*index);
    return {};
}

Result<void> Renderer::Impl::prepare(const Frame& frame, VkExtent2D size) {
    if (Result<void> sized = size_sun(sun_atlas_extent(frame.views.size(), frame.quality)); !sized) {
        return sized;
    }
    if (Result<void> ready = scene->prepare(frame, frames->slot(), size); !ready) {
        return ready;
    }
    if (Result<void> ready = particles->prepare(frame, frames->slot(), size, scene->view_addresses());
        !ready) {
        return ready;
    }
    if (Result<void> ready = lines->prepare(frame, frames->slot(), size); !ready) {
        return ready;
    }
    const std::array<const UiLayer*, 2> layers{&frame.ui, &debug_ui->finish()};
    return ui->prepare(layers, frames->slot(), size);
}

void Renderer::Impl::record(Passes& passes, const Frame& frame) {
    if (!scene->skin_jobs().empty()) {
        passes.run({.name = "skin", .color = {}, .depth = {}, .uses = {}},
                   [&](VkCommandBuffer commands) { skin->run(commands, scene->skin_jobs()); });
    }
    if (scene->shadow_tiles_to_draw() > 0) {
        passes.run({.name = "shadows",
                    .extent = {.width = kShadowAtlasSize, .height = kShadowAtlasSize},
                    .color = {},
                    .depth = {.target = &shadows.target},
                    .uses = {}},
                   [&](VkCommandBuffer commands) { scene->draw_shadows(commands); });
    }
    // Reverse-Z: the far plane is 0.
    constexpr VkClearValue kFar{.depthStencil = {.depth = 0.f}};
    if (scene->sun_has_shadow()) {
        passes.run({.name = "sun",
                    .extent = {.width = sun_extent.x, .height = sun_extent.y},
                    .color = {},
                    .depth = {.target = &sun.target, .clear = kFar},
                    .uses = {}},
                   [&](VkCommandBuffer commands) { scene->draw_sun(commands); });
    }
    passes.run({.name = "prepass",
                .extent = extent,
                .color = {},
                .depth = {.target = &depth.target, .clear = kFar},
                .uses = {}},
               [&](VkCommandBuffer commands) { scene->draw_depth(commands, samples); });
    passes.run({.name = "scene",
                .extent = extent,
                .color = {.target = &light.target, .clear = VkClearValue{.color = scene->background()}},
                .depth = {.target = &depth.target, .clear = {}, .keep = !particles->empty()},
                .uses = {{.target = shadows.target, .use = rhi::use::kSampled},
                         {.target = sun.target, .use = rhi::use::kSampled}}},
               [&](VkCommandBuffer commands) {
                   scene->draw(commands, samples);
                   if (!lines->empty()) {
                       lines->draw(commands, samples);
                   }
               });
    if (!particles->empty()) {
        passes.run({.name = "particles",
                    .extent = extent,
                    .color = {.target = &light.target},
                    .depth = {.target = &depth.target, .clear = {}, .keep = false},
                    .uses = {{.target = shadows.target, .use = rhi::use::kSampledByVertices},
                             {.target = sun.target, .use = rhi::use::kSampledByVertices}}},
                   [&](VkCommandBuffer commands) { particles->draw(commands, samples); });
    }
    passes.run({.name = "tonemap",
                .extent = extent,
                .color = {.target = &color.target, .clear = VkClearValue{}},
                .depth = {},
                .uses = {{.target = light.target, .use = rhi::use::kSampled}}},
               [&](VkCommandBuffer commands) {
                   tonemap->draw(commands, extent, light_texture.value_or(0), samples, frame.exposure);
               });
    if (!ui->empty()) {
        passes.run(
            {.name = "ui", .extent = extent, .color = {.target = &color.target}, .depth = {}, .uses = {}},
            [&](VkCommandBuffer commands) { ui->draw(commands, extent); });
    }
}

Result<void> Renderer::Impl::record_frame(VkCommandBuffer commands, Passes& passes, const Frame& frame,
                                          VkExtent2D size) {
    const Stopwatch recording;
    if (Result<void> ready = prepare(frame, size); !ready) {
        return ready;
    }
    frames->timer().begin(commands, "frame");
    record(passes, frame);
    record_milliseconds = recording.milliseconds();
    return {};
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
    Result<std::unique_ptr<Scene>> scene = Scene::create(*impl->device, kLightFormat, kDepthFormat);
    if (!scene) {
        return std::unexpected(std::move(scene).error());
    }
    impl->scene = std::move(*scene);
    Result<Impl::Owned> shadows = impl->create_target(
        "shadow_atlas", {.width = kShadowAtlasSize, .height = kShadowAtlasSize}, kDepthFormat,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT);
    if (!shadows) {
        return std::unexpected(std::move(shadows).error());
    }
    impl->shadows = *shadows;
    const Result<uint32_t> atlas = impl->device->bind_texture(impl->shadows.handle);
    if (!atlas) {
        return std::unexpected(atlas.error());
    }
    impl->scene->use_shadow_atlas(*atlas);
    Result<std::unique_ptr<SkinPass>> skin = SkinPass::create(*impl->device);
    if (!skin) {
        return std::unexpected(std::move(skin).error());
    }
    impl->skin = std::move(*skin);
    Result<std::unique_ptr<Particles>> particles =
        Particles::create(*impl->device, kLightFormat, kDepthFormat);
    if (!particles) {
        return std::unexpected(std::move(particles).error());
    }
    impl->particles = std::move(*particles);
    Result<std::unique_ptr<Lines>> lines = Lines::create(*impl->device, kLightFormat, kDepthFormat);
    if (!lines) {
        return std::unexpected(std::move(lines).error());
    }
    impl->lines = std::move(*lines);
    Result<std::unique_ptr<Tonemap>> tonemap = Tonemap::create(*impl->device, kColorFormat);
    if (!tonemap) {
        return std::unexpected(std::move(tonemap).error());
    }
    impl->tonemap = std::move(*tonemap);
    Result<std::unique_ptr<DebugUi>> debug_ui = DebugUi::create(*impl->scene, desc.window != nullptr);
    if (!debug_ui) {
        return std::unexpected(std::move(debug_ui).error());
    }
    impl->debug_ui = std::move(*debug_ui);
    Result<std::unique_ptr<UiPass>> ui = UiPass::create(*impl->device, kColorFormat);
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

Result<void> Renderer::replace_texture(TextureId id, std::string_view name, const assets::Texture& texture) {
    return impl_->scene->replace_texture(id, name, texture);
}

Result<void> Renderer::replace_material(MaterialId id, const Material& material) {
    return impl_->scene->replace_material(id, material);
}

void Renderer::remove_texture(TextureId id) {
    impl_->scene->remove_texture(id);
}

void Renderer::remove_model(std::span<const Part> parts) {
    impl_->scene->remove(parts);
}

Result<void> Renderer::replace_shader(std::string_view name, std::span<const uint32_t> spirv) {
    constexpr uint32_t kMagic = 0x07230203;
    if (spirv.size() < 5 || spirv[0] != kMagic) {
        return fail("the shader '{}' is not SPIR-V", name);
    }
    const auto set = [&]() -> Result<void> {
        if (name == "scene") {
            return impl_->scene->set_shader(spirv);
        }
        if (name == "skin") {
            return impl_->skin->set_shader(spirv);
        }
        if (name == "particles") {
            return impl_->particles->set_shader(spirv);
        }
        if (name == "lines") {
            return impl_->lines->set_shader(spirv);
        }
        if (name == "tonemap") {
            return impl_->tonemap->set_shader(spirv);
        }
        if (name == "ui") {
            return impl_->ui->set_shader(spirv);
        }
        return fail("no pass uses the shader '{}'", name);
    };
    impl_->device->begin_loading();
    Result<void> done = set();
    impl_->device->end_loading();
    return done;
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
        const auto texture = [&](uint32_t index) {
            return index != assets::kNone ? textures[index] : TextureId{};
        };
        const Material material{.base_color = source.base_color,
                                .emission = source.emission,
                                .metallic = source.metallic,
                                .roughness = source.roughness,
                                .color_texture = texture(source.color_texture),
                                .surface_texture = texture(source.surface_texture),
                                .normal_texture = texture(source.normal_texture),
                                .emission_texture = texture(source.emission_texture)};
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

void Renderer::begin_ui(const platform::Mouse& mouse, platform::Extent size, float seconds,
                        const platform::Typing& typing) {
    impl_->debug_ui->begin(mouse, typing, size, seconds);
}

UiWants Renderer::ui_wants() const {
    return impl_->debug_ui->wants();
}

std::vector<GpuTime> Renderer::gpu_times() const {
    std::vector<GpuTime> times;
    for (const rhi::GpuTime& time : impl_->frames->timer().times()) {
        times.push_back({.pass = time.name, .milliseconds = time.milliseconds});
    }
    return times;
}

std::vector<ViewStats> Renderer::view_stats() const {
    std::vector<ViewStats> stats = impl_->scene->stats();
    for (size_t i = 0; i < stats.size(); ++i) {
        stats[i].particles = impl_->particles->count(i);
    }
    return stats;
}

size_t Renderer::meshes_posed() const {
    return impl_->scene->skin_jobs().size();
}

size_t Renderer::shadow_tiles_drawn() const {
    return impl_->scene->shadow_tiles_to_draw();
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
    if (Result<void> sized = impl_->size_targets(target->extent, frame.quality); !sized) {
        return std::unexpected(std::move(sized).error());
    }
    Passes passes(commands, frames.timer());
    if (Result<void> recorded = impl_->record_frame(commands, passes, frame, target->extent); !recorded) {
        return std::unexpected(std::move(recorded).error());
    }

    Target window{.image = target->image, .view = target->view, .last = kAcquiredForCopy};
    passes.run({.name = "copy",
                .extent = target->extent,
                .color = {},
                .depth = {},
                .uses = {{.target = impl_->color.target, .use = rhi::use::kCopySource},
                         {.target = window, .use = rhi::use::kCopyTarget, .overwrite = true}}},
               [&](VkCommandBuffer) {
                   const VkOffset3D corner{.x = static_cast<int32_t>(target->extent.width),
                                           .y = static_cast<int32_t>(target->extent.height),
                                           .z = 1};
                   // A blit, not a copy: the window's channels may be in another order.
                   const VkImageBlit region{.srcSubresource = color_layer(),
                                            .srcOffsets = {{}, corner},
                                            .dstSubresource = color_layer(),
                                            .dstOffsets = {{}, corner}};
                   vkCmdBlitImage(commands, impl_->color.target.image, rhi::use::kCopySource.layout,
                                  target->image, rhi::use::kCopyTarget.layout, 1, &region, VK_FILTER_NEAREST);
               });
    rhi::barrier(commands, target->image, rhi::use::kCopyTarget, rhi::use::kPresent);
    frames.timer().end(commands);
    frames.end(
        {.wait = frames.acquired(), .signal = target->drawn, .wait_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT});
    impl_->swapchain->present(*target);
    return true;
}

Result<void> Renderer::draw_unseen(const Frame& frame, platform::Extent size) {
    const VkExtent2D extent{.width = size.width, .height = size.height};
    if (Result<void> sized = impl_->size_targets(extent, frame.quality); !sized) {
        return sized;
    }
    rhi::Frames& frames = *impl_->frames;
    VkCommandBuffer commands = frames.begin();
    Passes passes(commands, frames.timer());
    if (Result<void> recorded = impl_->record_frame(commands, passes, frame, extent); !recorded) {
        return recorded;
    }
    frames.timer().end(commands);
    frames.end();
    return {};
}

Result<assets::Picture> Renderer::capture(const Frame& frame, platform::Extent size) {
    const VkExtent2D extent{.width = size.width, .height = size.height};
    if (Result<void> sized = impl_->size_targets(extent, frame.quality); !sized) {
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
    Passes passes(commands, impl_->frames->timer());
    if (Result<void> recorded = impl_->record_frame(commands, passes, frame, extent); !recorded) {
        return std::unexpected(std::move(recorded).error());
    }
    impl_->frames->timer().end(commands); // the copy below is not part of a frame
    passes.run({.name = "copy",
                .extent = extent,
                .color = {},
                .depth = {},
                .uses = {{.target = impl_->color.target, .use = rhi::use::kCopySource}}},
               [&](VkCommandBuffer) {
                   const VkBufferImageCopy region{
                       .imageSubresource = color_layer(),
                       .imageExtent = {.width = size.width, .height = size.height, .depth = 1}};
                   vkCmdCopyImageToBuffer(commands, impl_->color.target.image, rhi::use::kCopySource.layout,
                                          device.get(*readback).buffer, 1, &region);
               });
    rhi::barrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    device.wait(impl_->frames->end());
    std::memcpy(picture.rgba.data(), device.get(*readback).mapped, picture.rgba.size());
    device.destroy(*readback);
    return picture;
}

} // namespace nr::render
