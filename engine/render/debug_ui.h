#pragma once

// Internal to engine/render: Dear ImGui's state, and its windows as triangles. The rest of the engine calls
// Renderer::begin_ui and then ImGui directly.

#include "input/devices.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "render/scene.h"
#include "render/ui.h"

#include <bitset>
#include <memory>
#include <string>

struct ImGuiContext;

namespace nr::render {

class DebugUi {
public:
    static Result<std::unique_ptr<DebugUi>> create(Scene& scene, bool system_clipboard);

    DebugUi(const DebugUi&) = delete;
    DebugUi& operator=(const DebugUi&) = delete;
    ~DebugUi();

    void begin(const platform::Mouse& mouse, const platform::Typing& typing, platform::Extent size,
               float seconds);
    UiWants wants() const;

    // Closes what begin() opened. Empty when it was not called for this frame.
    const UiLayer& finish();

private:
    DebugUi() = default;

    void type(const platform::Typing& typing);

    ImGuiContext* context_ = nullptr;
    bool open_ = false;
    UiLayer layer_;
    std::bitset<input::kKeyCount> down_; // to know when the second of two Ctrl keys is let go
    bool system_clipboard_ = false;
    std::string clipboard_; // what was copied without a window, or the last text read from the system
};

} // namespace nr::render
