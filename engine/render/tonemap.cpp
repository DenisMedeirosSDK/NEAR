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
};

} // namespace

Result<std::unique_ptr<Tonemap>> Tonemap::create(rhi::Device& device, VkFormat color) {
    std::unique_ptr<Tonemap> tonemap(new Tonemap(device));
    const Result<VkPipeline> pipeline = device.create_pipeline(
        {.name = "tonemap", .code = shaders::tonemap(), .color = color, .cull = VK_CULL_MODE_NONE});
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    tonemap->pipeline_ = *pipeline;
    return tonemap;
}

Tonemap::~Tonemap() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
}

void Tonemap::draw(VkCommandBuffer commands, VkExtent2D extent, uint32_t light, float exposure) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    device_.bind_globals(commands);
    rhi::set_view_rect(commands, {.extent = extent});
    const Constants constants{.light = light, .exposure = exposure};
    vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                       &constants);
    vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace nr::render
