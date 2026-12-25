#pragma once

// The editor: a scene, the interface around it, and what the mouse and the keyboard do to both. It opens no
// window: apps/near_editor gives it one, and tests give it clicks.

#include "core/error.h"
#include "editor/document.h"
#include "editor/gizmo.h"
#include "editor/inspector.h"
#include "editor/play.h"
#include "editor/viewport.h"
#include "game/present/changes.h"
#include "game/present/extract.h"
#include "input/devices.h"
#include "platform/platform.h"
#include "render/frame.h"
#include "render/renderer.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nr::editor {

struct Input {
    platform::Mouse mouse;
    platform::Typing typing;
    input::Keyboard keyboard;
    platform::Extent size; // of the window, in pixels
    float seconds = 1.f / 60.f;
};

class Editor {
public:
    // The renderer must stay where it is, and outlive the editor.
    static Result<std::unique_ptr<Editor>> create(Document document, render::Renderer& renderer,
                                                  const game::Folders& folders, PlaySettings play = {});

    // One frame. Then the renderer draws frame().
    void update(const Input& input);

    const render::Frame& frame() const { return frame_; }

    const Document& document() const { return document_; }

    // By name, which stays the same when the scene is read again. Empty when nothing is.
    const std::string& selected() const { return selected_; }

    // The game was opened by the button, or Ctrl+P, and has not been closed.
    bool playing() const { return play_.running(); }

    // The last thing that happened, as in the status line.
    std::string_view notice() const { return notice_; }

    Tool tool() const { return gizmo_.tool; }

    // Why the last value typed in the inspector was not accepted, or empty.
    std::string_view refusal() const { return inspector_.refusal(); }

    // Error when there is no such entity. Empty selects nothing.
    Result<void> select(std::string_view entity);
    // As near as shows the whole of what is selected.
    void look_at_selected();

    FlyCamera& camera() { return camera_; }

    // What `near edit` says about files that changed, which may be the scene itself. Shaders are for the one
    // who calls.
    void hear(const game::Change& change);

    // The scene changed in the file and here, and somebody has to choose: until then, a question is open.
    bool in_conflict() const { return conflict_; }

    // The person wants to leave. When there is something to save, a question opens first.
    void leave();

    bool left() const { return left_; }

    // What is wrong with files, as the interface shows it: one line for each.
    std::vector<std::string> problems() const;

    // Whether the mouse is turning the camera, and so the pointer should be hidden.
    bool flying() const { return flying_; }

private:
    Editor(Document document, render::Renderer& renderer, const game::Folders& folders, PlaySettings play);

    // Something of the scene that can be pointed at.
    struct Target {
        std::string name;
        game::Box box;
        bool drawn = true; // otherwise only as a mark: a lamp, a camera
        Vec3 color{1.f};
    };

    // Of the document, when it is another. What cannot be drawn is a problem to show, not a reason to leave.
    void capture();
    // False when nothing here uses the file.
    Result<bool> reload(const std::string& path);
    void save();
    void play();
    void step(const Result<void>& done, std::string notice);
    void draw_toolbar(float width);
    void draw_leaving(platform::Extent size);
    void draw_conflict(platform::Extent size);
    void draw_problems(platform::Extent size);
    void draw_new_entity();
    void create(const std::string& prefab);
    void duplicate();
    void erase();
    void draw_entities(float height);
    void shortcuts();
    void draw_status(const platform::Extent& size);
    void fly(const Input& input);
    const Target* under(const platform::Mouse& mouse, platform::Extent size) const;
    void draw_marks();

    Document document_;
    render::Renderer& renderer_;
    game::Extractor extractor_;
    render::Frame frame_;
    FlyCamera camera_;
    uint64_t captured_ = 0;       // the document's revision
    std::vector<Target> targets_; // by name
    std::string selected_;
    std::map<std::string, std::string> problems_; // by the file, or empty for what cannot be drawn
    std::vector<std::string> told_;               // by near edit
    std::vector<std::string> prefabs_;            // of the open list
    std::string notice_;                          // the last thing that happened, in the status line
    Inspector inspector_;
    Gizmo gizmo_;
    Play play_;
    int bots_ = 3;      // of the next match
    bool steps_ = true; // a drag of the gizmo goes in steps; Ctrl is the other way
    bool conflict_ = false;
    bool leaving_ = false;
    bool left_ = false;
    std::array<char, 64> filter_{};
    bool reveal_ = false; // scroll the list to what was selected elsewhere
    bool flying_ = false;
    bool was_left_ = false;
    bool was_right_ = false;
};

} // namespace nr::editor
