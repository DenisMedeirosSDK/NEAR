#pragma once

// Handles over the selected entity: arrows, rings and boxes to move, turn and scale it with the mouse. Only
// gizmo.cpp includes ImGuizmo, which draws them and says what the mouse does.

#include "core/error.h"
#include "core/math.h"
#include "editor/document.h"
#include "platform/platform.h"
#include "render/frame.h"

#include <cstdint>
#include <string>

namespace nr::editor {

enum class Tool : uint8_t { Move, Turn, Scale };

// What a drag goes in steps of.
inline constexpr float kMoveStep = 0.25f;
inline constexpr float kTurnStepDeg = 15.f;
inline constexpr float kScaleStep = 0.25f;

class Gizmo {
public:
    Tool tool = Tool::Move;

    // Once in each frame, between begin_ui() and what comes over it. An empty `entity`, or one without a
    // transform, has no handles. A whole drag is one step of the document.
    Result<void> draw(Document& document, const std::string& entity, const render::View& view,
                      platform::Extent size, bool steps);

    // The mouse is on it or drags it, so a click is not for the scene.
    bool busy() const { return busy_; }

private:
    bool busy_ = false;
    bool dragging_ = false;
    Gesture gesture_ = kAlone;
};

} // namespace nr::editor
