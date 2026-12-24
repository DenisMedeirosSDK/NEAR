#include "render/tonemap.h"

#include "render/shaders.h"
#include "rhi/commands.h"
#include "rhi/pipeline.h"

namespace nr::render {

namespace {

// Mirror of the structure in shaders/tonemap.slang.
struct Constants {
    uint32_t light;
    float exposure;
    uint32_t samples;
};

} // namespace

Result<std::unique_ptr<Tonemap>> Tonemap::create(rhi::Device& device, VkFormat color) {
    std::unique_ptr<Tonemap> tonemap(new Tonemap(device));
    tonemap->color_ = color;
    if (Result<void> set = tonemap->set_shader(shaders::tonemap()); !set) {
        return std::unexpected(std::move(set).error());
    }
    return tonemap;
}

Result<void> Tonemap::set_shader(std::span<const uint32_t> code) {
    const Result<VkPipeline> pipeline = device_.create_pipeline(
        {.name = "tonemap", .code = code, .color = color_, .cull = VK_CULL_MODE_NONE});
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
    pipeline_ = *pipeline;
    return {};
}

Tonemap::~Tonemap() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
}

void Tonemap::draw(VkCommandBuffer commands, VkExtent2D extent, uint32_t light, VkSampleCountFlagBits samples,
                   float exposure) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    device_.bind_globals(commands);
    rhi::set_view_rect(commands, {.extent = extent});
    const Constants constants{
        .light = light, .exposure = exposure, .samples = static_cast<uint32_t>(samples)};
    vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                       &constants);
    vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace nr::render
