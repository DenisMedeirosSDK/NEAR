#include "render/ui_pass.h"

#include "render/shaders.h"
#include "rhi/commands.h"

#include <algorithm>
#include <cstring>

namespace nr::render {

namespace {

// Mirrors the structure in shaders/ui.slang.
struct Constants {
    VkDeviceAddress vertices;
    VkDeviceAddress indices;
    Vec2 to_clip;
    uint32_t texture;
};

static_assert(sizeof(UiVertex) == 20, "shaders/ui.slang reads vertices of 5 words");

} // namespace

Result<std::unique_ptr<UiPass>> UiPass::create(rhi::Device& device, VkFormat color) {
    std::unique_ptr<UiPass> pass(new UiPass(device));
    pass->color_ = color;
    if (Result<void> set = pass->set_shader(shaders::ui()); !set) {
        return std::unexpected(std::move(set).error());
    }
    return pass;
}

UiPass::~UiPass() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
}

Result<void> UiPass::set_shader(std::span<const uint32_t> code) {
    const Result<VkPipeline> pipeline = device_.create_pipeline({.name = "ui",
                                                                 .code = code,
                                                                 .color = color_,
                                                                 .cull = VK_CULL_MODE_NONE,
                                                                 .blend = rhi::Blend::Straight});
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
    pipeline_ = *pipeline;
    return {};
}

Result<void> UiPass::prepare(std::span<const UiLayer* const> layers, uint32_t slot, VkExtent2D extent) {
    draws_.clear();
    size_t vertex_count = 0;
    size_t index_count = 0;
    for (const UiLayer* layer : layers) {
        vertex_count += layer->vertices.size();
        index_count += layer->indices.size();
    }
    if (index_count == 0) {
        return {};
    }
    const VkDeviceSize vertex_bytes = aligned(vertex_count * sizeof(UiVertex));
    const Result<rhi::Buffer> buffer = memory_.reserve(slot, vertex_bytes + index_count * sizeof(uint32_t));
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    vertices_ = buffer->address;
    indices_ = buffer->address + vertex_bytes;
    auto* vertices = static_cast<std::byte*>(buffer->mapped);
    auto* indices = reinterpret_cast<uint32_t*>(vertices + vertex_bytes);
    uint32_t first_vertex = 0;
    uint32_t first_index = 0;
    for (const UiLayer* layer : layers) {
        if (layer->indices.empty()) {
            continue;
        }
        std::memcpy(vertices + size_t{first_vertex} * sizeof(UiVertex), layer->vertices.data(),
                    layer->vertices.size() * sizeof(UiVertex));
        // From the start of the whole buffer, so the shader needs no offset.
        std::ranges::transform(layer->indices, indices + first_index,
                               [&](uint32_t index) { return first_vertex + index; });
        for (const UiDraw& draw : layer->draws) {
            const int32_t left = std::max(draw.clip.left, 0);
            const int32_t top = std::max(draw.clip.top, 0);
            const int32_t right = std::min(draw.clip.right, static_cast<int32_t>(extent.width));
            const int32_t bottom = std::min(draw.clip.bottom, static_cast<int32_t>(extent.height));
            if (right > left && bottom > top && draw.index_count > 0) {
                draws_.push_back({.clip = {.offset = {.x = left, .y = top},
                                           .extent = {.width = static_cast<uint32_t>(right - left),
                                                      .height = static_cast<uint32_t>(bottom - top)}},
                                  .first_index = first_index + draw.first_index,
                                  .index_count = draw.index_count,
                                  .texture = draw.texture.index});
            }
        }
        first_vertex += static_cast<uint32_t>(layer->vertices.size());
        first_index += static_cast<uint32_t>(layer->indices.size());
    }
    return {};
}

void UiPass::draw(VkCommandBuffer commands, VkExtent2D extent) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    device_.bind_globals(commands);
    rhi::set_view_rect(commands, {.extent = extent});
    for (const Draw& draw : draws_) {
        vkCmdSetScissor(commands, 0, 1, &draw.clip);
        const Constants constants{
            .vertices = vertices_,
            .indices = indices_,
            .to_clip = {2.f / static_cast<float>(extent.width), 2.f / static_cast<float>(extent.height)},
            .texture = draw.texture};
        vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                           &constants);
        vkCmdDraw(commands, draw.index_count, 1, draw.first_index, 0);
    }
}

} // namespace nr::render
