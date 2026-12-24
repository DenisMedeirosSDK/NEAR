#include "render/debug_ui.h"

#include "core/assert.h"
#include "render/shaders.h"
#include "rhi/commands.h"

#include <imgui.h>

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

static_assert(sizeof(ImDrawVert) == 20, "shaders/ui.slang reads vertices of 5 words");

} // namespace

Result<std::unique_ptr<DebugUi>> DebugUi::create(rhi::Device& device, Scene& scene, VkFormat color,
                                                 VkFormat depth) {
    std::unique_ptr<DebugUi> ui(new DebugUi(device));
    const Result<VkPipeline> pipeline = device.create_pipeline({.name = "ui",
                                                                .code = shaders::ui(),
                                                                .color = color,
                                                                .depth = depth,
                                                                .cull = VK_CULL_MODE_NONE,
                                                                .depth_write = false,
                                                                .depth_compare = VK_COMPARE_OP_ALWAYS,
                                                                .blend = true});
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    ui->pipeline_ = *pipeline;

    ui->context_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(ui->context_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // windows stay where the code puts them
    io.LogFilename = nullptr;
    io.BackendRendererName = "near";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    ImGui::StyleColorsDark();
    io.Fonts->AddFontDefault();
    // For text over the game, drawn at any size up to this one: the last of the list.
    ImFontConfig big;
    big.SizePixels = 64.f;
    io.Fonts->AddFontDefaultVector(&big);
    unsigned char* texels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&texels, &width, &height);
    assets::Picture font{
        .width = static_cast<uint32_t>(width), .height = static_cast<uint32_t>(height), .rgba = {}};
    font.rgba.assign(texels, texels + size_t{font.width} * font.height * 4);
    const Result<TextureId> texture = scene.add_texture("ui_font", font);
    if (!texture) {
        return std::unexpected(texture.error());
    }
    io.Fonts->SetTexID(ImTextureID{texture->index});
    return ui;
}

DebugUi::~DebugUi() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
    if (context_ != nullptr) {
        ImGui::DestroyContext(context_);
    }
}

void DebugUi::begin(const platform::Mouse& mouse, platform::Extent size, float seconds) {
    ImGui::SetCurrentContext(context_);
    if (open_) {
        ImGui::EndFrame(); // the last frame had nowhere to be drawn
    }
    open_ = true;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = {static_cast<float>(size.width), static_cast<float>(size.height)};
    io.DeltaTime = std::max(seconds, 1e-4f);
    io.AddMousePosEvent(mouse.x, mouse.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, mouse.left);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, mouse.right);
    io.AddMouseButtonEvent(ImGuiMouseButton_Middle, mouse.middle);
    if (mouse.wheel != 0.f) {
        io.AddMouseWheelEvent(0.f, mouse.wheel);
    }
    ImGui::NewFrame();
}

Result<void> DebugUi::prepare(uint32_t slot, VkExtent2D extent) {
    draws_.clear();
    if (!open_) {
        return {};
    }
    open_ = false;
    ImGui::SetCurrentContext(context_);
    ImGui::Render();
    const ImDrawData& data = *ImGui::GetDrawData();
    if (data.TotalIdxCount == 0) {
        return {};
    }
    const VkDeviceSize vertex_bytes =
        aligned(static_cast<VkDeviceSize>(data.TotalVtxCount) * sizeof(ImDrawVert));
    const Result<rhi::Buffer> buffer = memory_.reserve(
        slot, vertex_bytes + static_cast<VkDeviceSize>(data.TotalIdxCount) * sizeof(uint32_t));
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    vertices_ = buffer->address;
    indices_ = buffer->address + vertex_bytes;
    auto* vertices = static_cast<std::byte*>(buffer->mapped);
    auto* indices = reinterpret_cast<uint32_t*>(vertices + vertex_bytes);
    uint32_t first_vertex = 0;
    uint32_t first_index = 0;
    for (const ImDrawList* list : data.CmdLists) {
        const auto vertex_count = static_cast<uint32_t>(list->VtxBuffer.Size);
        std::memcpy(vertices + size_t{first_vertex} * sizeof(ImDrawVert), list->VtxBuffer.Data,
                    size_t{vertex_count} * sizeof(ImDrawVert));
        for (const ImDrawCmd& command : list->CmdBuffer) {
            NR_ASSERT(command.UserCallback == nullptr, "ImGui draw callbacks are not supported");
            // Indices count from the start of the whole buffer, so the shader needs no offset.
            for (uint32_t i = 0; i < command.ElemCount; ++i) {
                indices[first_index + i] =
                    first_vertex + command.VtxOffset + list->IdxBuffer.Data[command.IdxOffset + i];
            }
            const auto edge = [](float value, uint32_t size) {
                return static_cast<int32_t>(std::clamp(value, 0.f, static_cast<float>(size)));
            };
            const int32_t left = edge(command.ClipRect.x, extent.width);
            const int32_t top = edge(command.ClipRect.y, extent.height);
            const int32_t right = edge(command.ClipRect.z, extent.width);
            const int32_t bottom = edge(command.ClipRect.w, extent.height);
            if (right > left && bottom > top) {
                draws_.push_back({.clip = {.offset = {.x = left, .y = top},
                                           .extent = {.width = static_cast<uint32_t>(right - left),
                                                      .height = static_cast<uint32_t>(bottom - top)}},
                                  .first_index = first_index,
                                  .index_count = command.ElemCount,
                                  .texture = static_cast<uint32_t>(command.GetTexID())});
            }
            first_index += command.ElemCount;
        }
        first_vertex += vertex_count;
    }
    return {};
}

void DebugUi::draw(VkCommandBuffer commands, VkExtent2D extent) const {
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
