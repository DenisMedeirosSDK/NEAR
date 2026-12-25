#include "editor/gizmo.h"

#include "data/serialize.h"
#include "sim/components.h"

// clang-format off: the second one needs the first.
#include <imgui.h>
#include <ImGuizmo.h>
// clang-format on

#include <algorithm>
#include <cmath>

namespace nr::editor {

namespace {

// A drag gives numbers with every digit a float has; a file is read by people.
constexpr float kRound = 1000.f;
constexpr float kSmallest = 0.01f;
constexpr float kArrowPixels = 90.f;

Vec3 rounded(const Vec3& value) {
    return glm::round(value * kRound) / kRound + 0.f; // without -0
}

const float* first(const Vec3& vector) {
    return &vector.x;
}

float* first(Mat4& matrix) {
    return &matrix[0].x;
}

const float* first(const Mat4& matrix) {
    return &matrix[0].x;
}

// For the handles alone, which know nothing of a far plane at infinity.
Mat4 plain_projection(const render::Camera& camera, float aspect) {
    constexpr float kFar = 1000.f;
    return glm::perspectiveRH_ZO(camera.fov_y, aspect, camera.z_near, kFar);
}

} // namespace

Result<void> Gizmo::draw(Document& document, const std::string& entity, const render::View& view,
                         platform::Extent size, bool steps) {
    ImGuizmo::BeginFrame();
    const World& world = document.world();
    const Entity found = world.find(entity);
    const auto* transform = found != kNoEntity ? world.registry.try_get<Transform>(found) : nullptr;
    if (transform == nullptr) {
        busy_ = false;
        dragging_ = false;
        return {};
    }
    const float width = view.rect.width * static_cast<float>(size.width);
    const float height = view.rect.height * static_cast<float>(size.height);
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::AllowAxisFlip(false); // the arrow of +X always points to +X
    ImGuizmo::SetGizmoSizeClipSpace(2.f * kArrowPixels / width);
    ImGuizmo::SetRect(view.rect.x * static_cast<float>(size.width),
                      view.rect.y * static_cast<float>(size.height), width, height);
    // ImGuizmo does not find the handles of an axis when the eye is exactly in the plane across it, which is
    // where Editor::look_at_selected() puts it. This is less than a pixel to the side.
    const Vec3 aside(glm::distance(view.camera.position, transform->position) * 3e-4f);
    const Mat4 to_view = glm::inverse(glm::translate(Mat4(1.f), view.camera.position + aside) *
                                      glm::mat4_cast(view.camera.rotation));
    const Mat4 projection = plain_projection(view.camera, width / height);
    Mat4 matrix = glm::translate(Mat4(1.f), transform->position) * glm::mat4_cast(transform->rotation) *
                  glm::scale(Mat4(1.f), transform->scale);

    ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
    float step = kMoveStep;
    if (tool == Tool::Turn) {
        // Without the ring around the line of sight, which does not follow the size of the others.
        operation = ImGuizmo::ROTATE_X | ImGuizmo::ROTATE_Y | ImGuizmo::ROTATE_Z;
        step = kTurnStepDeg;
    } else if (tool == Tool::Scale) {
        operation = ImGuizmo::SCALE;
        step = kScaleStep;
    }
    const Vec3 snap(step);
    // Moving and turning follow the axes of the world, and scaling, those of the entity: there is no other.
    const bool moved = ImGuizmo::Manipulate(first(to_view), first(projection), operation,
                                            tool == Tool::Scale ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                                            first(matrix), nullptr, steps ? first(snap) : nullptr);
    const bool dragging = ImGuizmo::IsUsing();
    busy_ = dragging || ImGuizmo::IsOver();
    if (dragging && !dragging_) {
        gesture_ = document.new_gesture();
    }
    dragging_ = dragging;
    if (!moved) {
        return {};
    }

    const Vec3 scale{glm::length(Vec3(matrix[0])), glm::length(Vec3(matrix[1])),
                     glm::length(Vec3(matrix[2]))};
    switch (tool) {
    case Tool::Move:
        return document.set(entity, "transform", "position", data::write(rounded(Vec3(matrix[3]))), gesture_);
    case Tool::Turn: {
        const Mat3 axes(Vec3(matrix[0]) / scale.x, Vec3(matrix[1]) / scale.y, Vec3(matrix[2]) / scale.z);
        return document.set(entity, "transform", "rotation",
                            data::write(glm::normalize(glm::quat_cast(axes))), gesture_);
    }
    case Tool::Scale:
        return document.set(entity, "transform", "scale",
                            data::write(glm::max(rounded(scale), Vec3(kSmallest))), gesture_);
    }
    return {};
}

} // namespace nr::editor
