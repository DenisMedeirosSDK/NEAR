#pragma once

// Internal to engine/render: Dear ImGui's state, and its windows as triangles. The rest of the engine calls
// Renderer::begin_ui and then ImGui directly.

#include "platform/platform.h"
#include "render/scene.h"
#include "render/ui.h"

#include <memory>

struct ImGuiContext;

namespace nr::render {

class DebugUi {
public:
    static Result<std::unique_ptr<DebugUi>> create(Scene& scene);

    DebugUi(const DebugUi&) = delete;
    DebugUi& operator=(const DebugUi&) = delete;
    ~DebugUi();

    void begin(const platform::Mouse& mouse, platform::Extent size, float seconds);

    // Closes what begin() opened. Empty when it was not called for this frame.
    const UiLayer& finish();

private:
    DebugUi() = default;

    ImGuiContext* context_ = nullptr;
    bool open_ = false;
    UiLayer layer_;
};

} // namespace nr::render
