#include "render/debug_ui.h"

#include "core/assert.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

namespace nr::render {

namespace {

// So that its vertices are copied as they are.
static_assert(sizeof(ImDrawVert) == sizeof(UiVertex) && offsetof(ImDrawVert, uv) == offsetof(UiVertex, uv) &&
              offsetof(ImDrawVert, col) == offsetof(UiVertex, color));

using input::Key;

ImGuiKey key_of(Key key) {
    if (key >= Key::A && key <= Key::Z) {
        return static_cast<ImGuiKey>(ImGuiKey_A + (std::to_underlying(key) - std::to_underlying(Key::A)));
    }
    if (key >= Key::Digit0 && key <= Key::Digit9) {
        return static_cast<ImGuiKey>(ImGuiKey_0 +
                                     (std::to_underlying(key) - std::to_underlying(Key::Digit0)));
    }
    switch (key) {
    case Key::Space:
        return ImGuiKey_Space;
    case Key::Enter:
        return ImGuiKey_Enter;
    case Key::Escape:
        return ImGuiKey_Escape;
    case Key::Tab:
        return ImGuiKey_Tab;
    case Key::Backspace:
        return ImGuiKey_Backspace;
    case Key::Delete:
        return ImGuiKey_Delete;
    case Key::Home:
        return ImGuiKey_Home;
    case Key::End:
        return ImGuiKey_End;
    case Key::PageUp:
        return ImGuiKey_PageUp;
    case Key::PageDown:
        return ImGuiKey_PageDown;
    case Key::LeftShift:
        return ImGuiKey_LeftShift;
    case Key::RightShift:
        return ImGuiKey_RightShift;
    case Key::LeftCtrl:
        return ImGuiKey_LeftCtrl;
    case Key::RightCtrl:
        return ImGuiKey_RightCtrl;
    case Key::LeftAlt:
        return ImGuiKey_LeftAlt;
    case Key::RightAlt:
        return ImGuiKey_RightAlt;
    case Key::Up:
        return ImGuiKey_UpArrow;
    case Key::Down:
        return ImGuiKey_DownArrow;
    case Key::Left:
        return ImGuiKey_LeftArrow;
    case Key::Right:
        return ImGuiKey_RightArrow;
    default:
        return ImGuiKey_None; // the mouse's buttons go another way
    }
}

platform::Cursor cursor_of(ImGuiMouseCursor cursor) {
    using platform::Cursor;
    switch (cursor) {
    case ImGuiMouseCursor_TextInput:
        return Cursor::Text;
    case ImGuiMouseCursor_ResizeAll:
        return Cursor::Move;
    case ImGuiMouseCursor_ResizeNS:
        return Cursor::NorthSouth;
    case ImGuiMouseCursor_ResizeEW:
        return Cursor::EastWest;
    case ImGuiMouseCursor_ResizeNESW:
        return Cursor::NortheastSouthwest;
    case ImGuiMouseCursor_ResizeNWSE:
        return Cursor::NorthwestSoutheast;
    case ImGuiMouseCursor_Hand:
        return Cursor::Hand;
    case ImGuiMouseCursor_NotAllowed:
        return Cursor::NotAllowed;
    default:
        return Cursor::Arrow;
    }
}

} // namespace

Result<std::unique_ptr<DebugUi>> DebugUi::create(Scene& scene, bool system_clipboard) {
    std::unique_ptr<DebugUi> ui(new DebugUi());
    ui->context_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(ui->context_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // windows stay where the code puts them
    io.LogFilename = nullptr;
    io.BackendRendererName = "near";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_HasMouseCursors;
    ui->system_clipboard_ = system_clipboard;
    // Always ours: on Windows, ImGui's own would touch the clipboard of whoever runs the tests.
    ImGuiPlatformIO& system = ImGui::GetPlatformIO();
    system.Platform_ClipboardUserData = ui.get();
    system.Platform_GetClipboardTextFn = [](ImGuiContext* /*context*/) -> const char* {
        auto& self = *static_cast<DebugUi*>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
        if (self.system_clipboard_) {
            self.clipboard_ = platform::Platform::clipboard();
        }
        return self.clipboard_.c_str();
    };
    system.Platform_SetClipboardTextFn = [](ImGuiContext* /*context*/, const char* text) {
        auto& self = *static_cast<DebugUi*>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
        self.clipboard_ = text;
        if (self.system_clipboard_) {
            platform::Platform::set_clipboard(self.clipboard_);
        }
    };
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

void DebugUi::type(const platform::Typing& typing) {
    ImGuiIO& io = ImGui::GetIO();
    const auto is_down = [&](Key left, Key right) {
        return down_.test(std::to_underlying(left)) || down_.test(std::to_underlying(right));
    };
    for (const platform::KeyChange& change : typing.keys) {
        down_.set(std::to_underlying(change.key), change.down);
        // Before the key itself, so that a shortcut sees them.
        io.AddKeyEvent(ImGuiMod_Ctrl, is_down(Key::LeftCtrl, Key::RightCtrl));
        io.AddKeyEvent(ImGuiMod_Shift, is_down(Key::LeftShift, Key::RightShift));
        io.AddKeyEvent(ImGuiMod_Alt, is_down(Key::LeftAlt, Key::RightAlt));
        if (const ImGuiKey key = key_of(change.key); key != ImGuiKey_None) {
            io.AddKeyEvent(key, change.down);
        }
    }
    io.AddInputCharactersUTF8(typing.text.c_str());
}

UiWants DebugUi::wants() const {
    ImGui::SetCurrentContext(context_);
    const ImGuiIO& io = ImGui::GetIO();
    return {
        .mouse = io.WantCaptureMouse, .text = io.WantTextInput, .cursor = cursor_of(ImGui::GetMouseCursor())};
}

void DebugUi::begin(const platform::Mouse& mouse, const platform::Typing& typing, platform::Extent size,
                    float seconds) {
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
    type(typing);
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
