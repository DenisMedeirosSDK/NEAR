#include "render/skin.h"

#include "render/shaders.h"
#include "rhi/commands.h"

namespace nr::render {

namespace {

constexpr uint32_t kGroup = 64; // numthreads in the shader

struct Constants {
    VkDeviceAddress source;
    VkDeviceAddress skins;
    VkDeviceAddress joints;
    VkDeviceAddress moved;
    Vec4 source_cube;
    Vec4 moved_cube;
    uint32_t count;
};

static_assert(sizeof(Constants) <= rhi::kPushConstantBytes);

} // namespace

Result<std::unique_ptr<SkinPass>> SkinPass::create(rhi::Device& device) {
    std::unique_ptr<SkinPass> pass(new SkinPass(device));
    if (Result<void> set = pass->set_shader(shaders::skin()); !set) {
        return std::unexpected(std::move(set).error());
    }
    return pass;
}

SkinPass::~SkinPass() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
}

Result<void> SkinPass::set_shader(std::span<const uint32_t> code) {
    const Result<VkPipeline> pipeline = device_.create_compute_pipeline("skin", code);
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
    pipeline_ = *pipeline;
    return {};
}

void SkinPass::run(VkCommandBuffer commands, std::span<const SkinJob> jobs) const {
    rhi::barrier(commands, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_NONE,
                 VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    for (const SkinJob& job : jobs) {
        const Constants constants{.source = job.source,
                                  .skins = job.skins,
                                  .joints = job.joints,
                                  .moved = job.moved,
                                  .source_cube = Vec4(job.source_cube.origin, job.source_cube.size),
                                  .moved_cube = Vec4(job.moved_cube.origin, job.moved_cube.size),
                                  .count = job.vertex_count};
        vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                           &constants);
        vkCmdDispatch(commands, (job.vertex_count + kGroup - 1) / kGroup, 1, 1);
    }
    rhi::barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

} // namespace nr::render
