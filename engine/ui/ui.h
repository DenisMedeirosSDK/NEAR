#pragma once

// The game's interface: documents in assets/ui/, written in RML and RCSS, which are close to HTML and CSS,
// and laid out by RmlUi. Its headers stay in this module. A document shows data and never reads the game:
// whoever opens it gives a JSON object, and {{ name }} in the text is one of its members.
//
//   Result<std::unique_ptr<ui::Ui>> ui = ui::Ui::create({.assets = "assets", .cooked = ".near/cooked",
//                                                        .renderer = &renderer});
//   Result<std::unique_ptr<ui::Document>> menu = (*ui)->open("ui/menu.rml", data, {.width = 1280, ...});
//   each frame:  (*ui)->begin_frame(seconds);  (*menu)->set_data(data);  (*menu)->draw(frame.ui);

#include "core/error.h"
#include "data/json.h"
#include "render/ui.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nr::render {
class Renderer;
} // namespace nr::render

namespace nr::ui {

// The part of the frame a document fills, in pixels.
struct Place {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    float scale = 1.f; // pixels for each `dp` in the document

    bool operator==(const Place&) const = default;
};

// Documents are written for a view 1080 pixels high, and keep their proportions in another.
constexpr float scale_for(uint32_t height) {
    return static_cast<float>(height) / 1080.f;
}

struct Desc {
    std::filesystem::path assets;
    std::filesystem::path cooked;
    // Holds the letters and pictures. Without one, documents are laid out and checked, but have no textures.
    render::Renderer* renderer = nullptr;
};

// What a document did since it was opened. When neither the data nor the place changes, none of it grows.
struct Work {
    uint64_t layouts = 0;    // times that positions and sizes were computed
    uint64_t geometries = 0; // boxes and lines of text turned into triangles, in every document
};

class Document {
public:
    ~Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    // The same members as when it was opened, each of the same type. What did not change costs a comparison.
    void set_data(const json::Value& data);
    void place(const Place& place);

    // Brings it up to date and adds it to the layer, over what is there. What goes wrong is logged.
    void draw(render::UiLayer& out);

    Work work() const;

private:
    friend class Ui;
    struct State;

    explicit Document(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

// One at a time in the process, because RmlUi keeps its state in globals, and always on the same thread.
class Ui {
public:
    static Result<std::unique_ptr<Ui>> create(const Desc& desc);

    // After its documents, and before the renderer.
    ~Ui();
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    // `path` is logical: "ui/menu.rml". Any problem in the document, its style, its data or its pictures
    // refuses it; the message has one line for each, as "ui/menu.rml:12: what is wrong".
    Result<std::unique_ptr<Document>> open(std::string_view path, const json::Value& data,
                                           const Place& place);

    // The file of a picture, as in "textures/crown.png", changed: documents show the new one from the next
    // frame on. False when none uses it.
    bool reload_picture(std::string_view path);

    // How many alphabets were drawn so far, one for each size and style of letters, in every document. A
    // large one takes tens of milliseconds: draw something with it before the time matters.
    uint64_t letters() const;

    // Before the first document of a frame. The time moves what the style animates.
    void begin_frame(float seconds);

    struct State; // internal to engine/ui

private:
    explicit Ui(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

// The example of what a document shows, to see and check it without the game: "ui/menu.json" for
// "ui/menu.rml". An empty object when there is none.
Result<json::Value> example_data(const std::filesystem::path& assets, std::string_view path);

// Opens every document in assets/ui/ with its example, without a GPU. One line for each problem.
std::vector<std::string> check_documents(const std::filesystem::path& assets,
                                         const std::filesystem::path& cooked);

} // namespace nr::ui
