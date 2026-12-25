#include "render/particles.h"

#include "render/shaders.h"
#include "rhi/commands.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace nr::render {

namespace {

// Mirrors of the structures in shaders/particles.slang.
struct GpuParticle {
    Vec3 position;
    float size;
    Vec3 color;
    float opacity;
    Vec3 stretch;
    float glow;
    float angle;
    float strength;
    uint32_t shape;
    uint32_t unused;
};

static_assert(sizeof(GpuParticle) == 64);

struct Constants {
    VkDeviceAddress view;
    VkDeviceAddress particles;
    VkDeviceAddress visible;
};

static_assert(sizeof(Constants) <= rhi::kPushConstantBytes);

constexpr uint32_t kCornersPerParticle = 6;

} // namespace

void sort_far_first(std::span<const float> distances, std::vector<uint32_t>& order,
                    std::vector<uint32_t>& spare) {
    // The bits of a positive float grow with it, so the highest ones are a logarithmic scale. Two rounds of
    // counting, of 8 bits each: with 8 thousand particles, a tenth of the time of std::sort.
    constexpr float kNearest = 0.0625f;
    constexpr float kFarthest = 4095.f; // 16 doublings, less one step
    const uint32_t lowest = std::bit_cast<uint32_t>(kNearest);
    const auto key = [&](uint32_t i) {
        const float distance = std::clamp(distances[i], kNearest, kFarthest);
        return 0xffffu - ((std::bit_cast<uint32_t>(distance) - lowest) >> 11);
    };
    const size_t count = distances.size();
    order.resize(count);
    spare.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        spare[i] = i;
    }
    for (const uint32_t shift : {0u, 8u}) {
        std::array<uint32_t, 257> starts{};
        for (const uint32_t i : spare) {
            ++starts[((key(i) >> shift) & 0xffu) + 1];
        }
        for (size_t digit = 1; digit < starts.size(); ++digit) {
            starts[digit] += starts[digit - 1];
        }
        for (const uint32_t i : spare) {
            order[starts[(key(i) >> shift) & 0xffu]++] = i;
        }
        std::swap(order, spare);
    }
    std::swap(order, spare);
}

Result<std::unique_ptr<Particles>> Particles::create(rhi::Device& device, VkFormat color, VkFormat depth) {
    std::unique_ptr<Particles> particles(new Particles(device));
    particles->color_ = color;
    particles->depth_ = depth;
    if (Result<void> set = particles->set_shader(shaders::particles()); !set) {
        return std::unexpected(std::move(set).error());
    }
    return particles;
}

Particles::~Particles() = default;

Result<void> Particles::set_shader(std::span<const uint32_t> code) {
    Result<Pipelines> pipelines = Pipelines::create(device_, {.name = "particles",
                                                              .code = code,
                                                              .color = color_,
                                                              .depth = depth_,
                                                              .cull = VK_CULL_MODE_NONE,
                                                              .depth_write = false,
                                                              .blend = rhi::Blend::Premultiplied});
    if (!pipelines) {
        return std::unexpected(std::move(pipelines).error());
    }
    pipelines_ = std::move(*pipelines);
    return {};
}

Result<void> Particles::prepare(const Frame& frame, uint32_t slot, VkExtent2D extent,
                                std::span<const VkDeviceAddress> views) {
    views_.clear();
    drawn_ = 0;
    const std::span<const Particle> all = frame.particles;
    if (all.empty()) {
        return {};
    }
    const VkDeviceSize particle_bytes = aligned(all.size() * sizeof(GpuParticle));
    const VkDeviceSize visible_bytes = aligned(all.size() * sizeof(uint32_t));
    const Result<rhi::Buffer> buffer =
        memory_.reserve(slot, particle_bytes + visible_bytes * frame.views.size());
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    auto* memory = static_cast<std::byte*>(buffer->mapped);
    particles_ = buffer->address;
    for (size_t i = 0; i < all.size(); ++i) {
        const Particle& particle = all[i];
        const GpuParticle gpu{.position = particle.position,
                              .size = particle.size,
                              .color = particle.color,
                              .opacity = particle.opacity,
                              .stretch = particle.stretch,
                              .glow = particle.glow,
                              .angle = particle.angle,
                              .strength = particle.strength,
                              .shape = static_cast<uint32_t>(particle.shape),
                              .unused = 0};
        std::memcpy(memory + i * sizeof(gpu), &gpu, sizeof(gpu));
    }
    VkDeviceSize offset = particle_bytes;
    for (const View& view : frame.views) {
        const VkRect2D rect = pixels(view.rect, extent);
        if (rect.extent.width == 0 || rect.extent.height == 0) {
            continue;
        }
        const Frustum frustum(world_to_clip(view.camera, aspect_of(rect)));
        const Vec3 forward = view.camera.rotation * Vec3(0.f, 0.f, -1.f);
        visible_.clear();
        distances_.clear();
        for (uint32_t i = 0; i < all.size(); ++i) {
            const Particle& particle = all[i];
            if (particle.rank >= frame.quality.particles || particle.opacity <= 0.f) {
                continue;
            }
            const float radius = 0.5f * (particle.size * 1.4143f + glm::length(particle.stretch));
            if (frustum.touches({.center = particle.position, .radius = radius})) {
                visible_.push_back(i);
                distances_.push_back(glm::dot(particle.position - view.camera.position, forward));
            }
        }
        sort_far_first(distances_, order_, spare_);
        for (uint32_t& i : order_) {
            i = visible_[i];
        }
        std::memcpy(memory + offset, order_.data(), order_.size() * sizeof(uint32_t));
        const auto count = static_cast<uint32_t>(order_.size());
        views_.push_back({.rect = rect,
                          .view = views[views_.size()],
                          .visible = buffer->address + offset,
                          .count = count});
        drawn_ += count;
        offset += visible_bytes;
    }
    return {};
}

void Particles::draw(VkCommandBuffer commands, VkSampleCountFlagBits samples) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.get(samples));
    for (const ViewDraw& view : views_) {
        if (view.count == 0) {
            continue;
        }
        rhi::set_view_rect(commands, view.rect);
        const Constants constants{.view = view.view, .particles = particles_, .visible = view.visible};
        vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                           &constants);
        vkCmdDraw(commands, view.count * kCornersPerParticle, 1, 0, 0);
    }
}

} // namespace nr::render
