// The part of Device that creates pipelines and keeps the driver's compiled code on disk.

#include "rhi/pipeline.h"

#include "core/file.h"
#include "core/hash.h"
#include "core/log.h"
#include "core/time.h"
#include "rhi/device.h"

#include <array>
#include <cstring>
#include <format>
#include <system_error>
#include <vector>

namespace nr::rhi {

namespace {

// Drivers check their own header, but not the rest: a damaged file could crash them. So the file starts with
// a hash of what follows.
constexpr size_t kHashBytes = sizeof(uint64_t);

std::vector<std::byte> read_cache(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return {};
    }
    Result<std::vector<std::byte>> file = read_bytes(path);
    if (!file || file->size() <= kHashBytes) {
        log::warn("rhi", "ignoring the pipeline cache {}: {}", path_to_utf8(path),
                  file ? "it is too short" : file.error().to_string());
        return {};
    }
    uint64_t expected = 0;
    std::memcpy(&expected, file->data(), kHashBytes);
    file->erase(file->begin(), file->begin() + kHashBytes);
    if (hash_bytes(*file) != expected) {
        log::warn("rhi", "ignoring the pipeline cache {}: it is damaged", path_to_utf8(path));
        return {};
    }
    return std::move(*file);
}

} // namespace

Result<void> Device::create_pipeline_objects() {
    const std::vector<std::byte> saved = read_cache(pipeline_cache_path_);
    pipeline_cache_hash_ = hash_bytes(saved);
    const VkPipelineCacheCreateInfo cache{.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
                                          .initialDataSize = saved.size(),
                                          .pInitialData = saved.data()};
    if (const VkResult result = vkCreatePipelineCache(device_, &cache, nullptr, &pipeline_cache_);
        result != VK_SUCCESS) {
        return fail("cannot create the pipeline cache: {}", to_string(result));
    }
    set_name(pipeline_cache_, "pipeline_cache");

    const VkPushConstantRange constants{
        .stageFlags = VK_SHADER_STAGE_ALL, .offset = 0, .size = kPushConstantBytes};
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                            .setLayoutCount = 1,
                                            .pSetLayouts = &global_layout_,
                                            .pushConstantRangeCount = 1,
                                            .pPushConstantRanges = &constants};
    if (const VkResult result = vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline_layout_);
        result != VK_SUCCESS) {
        return fail("cannot create the pipeline layout: {}", to_string(result));
    }
    set_name(pipeline_layout_, "pipeline_layout");
    return {};
}

void Device::destroy_pipeline_objects() {
    save_pipeline_cache();
    vkDestroyPipelineCache(device_, pipeline_cache_, nullptr);
    vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    vkDestroySampler(device_, sampler_, nullptr);
    vkDestroySampler(device_, shadow_sampler_, nullptr);
    vkDestroyDescriptorPool(device_, global_pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, global_layout_, nullptr);
}

void Device::save_pipeline_cache() {
    if (pipeline_cache_path_.empty() || pipeline_cache_ == VK_NULL_HANDLE) {
        return;
    }
    size_t size = 0;
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, nullptr) != VK_SUCCESS || size == 0) {
        return;
    }
    std::vector<std::byte> file(kHashBytes + size);
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, file.data() + kHashBytes) != VK_SUCCESS) {
        return;
    }
    file.resize(kHashBytes + size);
    const uint64_t hash = hash_bytes(std::span(file).subspan(kHashBytes));
    if (hash == pipeline_cache_hash_) {
        return;
    }
    std::memcpy(file.data(), &hash, kHashBytes);
    if (const Result<void> written = write_atomic(pipeline_cache_path_, file); !written) {
        log::warn("rhi", "the pipeline cache was not saved: {}", written.error().to_string());
        return;
    }
    pipeline_cache_hash_ = hash;
}

void Device::end_loading() {
    loading_ = false;
    save_pipeline_cache();
}

Result<VkShaderModule> Device::create_module(std::string_view name, std::span<const uint32_t> code) {
    if (!loading_) {
        log::error("rhi",
                   "the pipeline '{}' was created during the game, which stalls the frame; create it "
                   "while loading",
                   name);
    }
    const VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                        .codeSize = code.size_bytes(),
                                        .pCode = code.data()};
    VkShaderModule module = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(device_, &info, nullptr, &module);
        result != VK_SUCCESS) {
        return fail("cannot load the shader of the pipeline '{}': {}", name, to_string(result));
    }
    set_name(module, name);
    return module;
}

Result<VkPipeline> Device::create_compute_pipeline(std::string_view name, std::span<const uint32_t> code) {
    const Stopwatch clock;
    const Result<VkShaderModule> module = create_module(name, code);
    if (!module) {
        return std::unexpected(module.error());
    }
    const VkComputePipelineCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = *module,
                  .pName = "compute_main"},
        .layout = pipeline_layout_};
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateComputePipelines(device_, pipeline_cache_, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device_, *module, nullptr);
    if (result != VK_SUCCESS) {
        return fail("cannot create the pipeline '{}': {}", name, to_string(result));
    }
    set_name(pipeline, name);
    log::debug("rhi", "pipeline '{}' ready in {:.1f} ms", name, clock.seconds() * 1000.0);
    return pipeline;
}

Result<VkPipeline> Device::create_pipeline(const PipelineDesc& desc) {
    const Stopwatch clock;
    const Result<VkShaderModule> loaded = create_module(desc.name, desc.code);
    if (!loaded) {
        return std::unexpected(loaded.error());
    }
    const VkShaderModule module = *loaded;

    const std::array stages{
        VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        .stage = VK_SHADER_STAGE_VERTEX_BIT,
                                        .module = module,
                                        .pName = desc.vertex},
        VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                                        .module = module,
                                        .pName = desc.fragment}};
    // Vertices are read from buffers by address, so there is no vertex input.
    const VkPipelineVertexInputStateCreateInfo vertex_input{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    const VkPipelineInputAssemblyStateCreateInfo assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = desc.topology};
    const VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1};
    const VkPipelineRasterizationStateCreateInfo raster{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = desc.cull,
        // Counted after set_view_rect's flip, so it matches the engine's axes.
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.f};
    const VkPipelineMultisampleStateCreateInfo samples{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = desc.samples};
    const bool has_depth = desc.depth != VK_FORMAT_UNDEFINED;
    const VkPipelineDepthStencilStateCreateInfo depth{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = has_depth ? VK_TRUE : VK_FALSE,
        .depthWriteEnable = has_depth && desc.depth_write ? VK_TRUE : VK_FALSE,
        .depthCompareOp = desc.depth_compare};
    const VkPipelineColorBlendAttachmentState attachment{
        .blendEnable = desc.blend != Blend::None ? VK_TRUE : VK_FALSE,
        .srcColorBlendFactor =
            desc.blend == Blend::Premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                          VK_COLOR_COMPONENT_A_BIT};
    const uint32_t colors = desc.color != VK_FORMAT_UNDEFINED ? 1 : 0;
    const VkPipelineColorBlendStateCreateInfo blend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = colors,
        .pAttachments = &attachment};
    constexpr std::array kDynamic{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = static_cast<uint32_t>(kDynamic.size()),
        .pDynamicStates = kDynamic.data()};
    const VkPipelineRenderingCreateInfo targets{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                                .colorAttachmentCount = colors,
                                                .pColorAttachmentFormats = &desc.color,
                                                .depthAttachmentFormat = desc.depth};
    const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                            .pNext = &targets,
                                            .stageCount = desc.fragment != nullptr ? 2u : 1u,
                                            .pStages = stages.data(),
                                            .pVertexInputState = &vertex_input,
                                            .pInputAssemblyState = &assembly,
                                            .pViewportState = &viewport,
                                            .pRasterizationState = &raster,
                                            .pMultisampleState = &samples,
                                            .pDepthStencilState = &depth,
                                            .pColorBlendState = &blend,
                                            .pDynamicState = &dynamic,
                                            .layout = pipeline_layout_};
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateGraphicsPipelines(device_, pipeline_cache_, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device_, module, nullptr);
    if (result != VK_SUCCESS) {
        return fail("cannot create the pipeline '{}': {}", desc.name, to_string(result));
    }
    set_name(pipeline, desc.name);
    log::debug("rhi", "pipeline '{}' ready in {:.1f} ms", desc.name, clock.seconds() * 1000.0);
    return pipeline;
}

} // namespace nr::rhi
