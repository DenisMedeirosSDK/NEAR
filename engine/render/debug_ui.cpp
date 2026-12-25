#include "render/debug_ui.h"

#include "core/assert.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace nr::render {

namespace {

// So that its vertices are copied as they are.
static_assert(sizeof(ImDrawVert) == sizeof(UiVertex) && offsetof(ImDrawVert, uv) == offsetof(UiVertex, uv) &&
              offsetof(ImDrawVert, col) == offsetof(UiVertex, color));

} // namespace

Result<std::unique_ptr<DebugUi>> DebugUi::create(Scene& scene) {
    std::unique_ptr<DebugUi> ui(new DebugUi());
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

const UiLayer& DebugUi::finish() {
    layer_.clear();
    if (!open_) {
        return layer_;
    }
    open_ = false;
    ImGui::SetCurrentContext(context_);
    ImGui::Render();
    const ImDrawData& data = *ImGui::GetDrawData();
    layer_.vertices.resize(static_cast<size_t>(data.TotalVtxCount));
    layer_.indices.reserve(static_cast<size_t>(data.TotalIdxCount));
    uint32_t first_vertex = 0;
    for (const ImDrawList* list : data.CmdLists) {
        if (list->VtxBuffer.Size == 0) {
            continue;
        }
        const auto vertex_count = static_cast<uint32_t>(list->VtxBuffer.Size);
        // As void: GCC warns of raw copies into a type with default values.
        std::memcpy(static_cast<void*>(layer_.vertices.data() + first_vertex), list->VtxBuffer.Data,
                    size_t{vertex_count} * sizeof(UiVertex));
        for (const ImDrawCmd& command : list->CmdBuffer) {
            NR_ASSERT(command.UserCallback == nullptr, "ImGui draw callbacks are not supported");
            layer_.draws.push_back({.clip = {.left = static_cast<int32_t>(command.ClipRect.x),
                                             .top = static_cast<int32_t>(command.ClipRect.y),
                                             .right = static_cast<int32_t>(command.ClipRect.z),
                                             .bottom = static_cast<int32_t>(command.ClipRect.w)},
                                    .first_index = static_cast<uint32_t>(layer_.indices.size()),
                                    .index_count = command.ElemCount,
                                    .texture = {static_cast<uint32_t>(command.GetTexID())}});
            for (uint32_t i = 0; i < command.ElemCount; ++i) {
                layer_.indices.push_back(first_vertex + command.VtxOffset +
                                         list->IdxBuffer.Data[command.IdxOffset + i]);
            }
        }
        first_vertex += vertex_count;
    }
    return layer_;
}

} // namespace nr::render
