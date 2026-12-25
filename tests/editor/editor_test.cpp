// The editor with a mouse and a keyboard made of code. It needs a GPU, for the interface.

#include "core/file.h"
#include "data/describe.h"
#include "editor/document.h"
#include "editor/editor.h"
#include "game/sim/schema.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

using namespace nr;
using namespace nr::editor;
using input::Key;

namespace {

constexpr platform::Extent kSize{.width = 1200, .height = 640};
constexpr Vec2 kNowhere{-1.f, -1.f};

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

struct Desk {
    static constexpr int kNotTwice = 30; // frames after which a click does not make a double one

    render::Renderer& renderer;
    std::unique_ptr<Editor> editor;

    Desk(render::Renderer& to, const std::string& scene, const game::Folders& folders = asset_folders())
        : renderer(to)
        , editor(must(Editor::create(must(Document::open(game::make_schema(), folders.assets, scene)), to,
                                     folders))) {
        rest(3);
    }

    void hear(const std::string& path) {
        editor->hear({.kind = game::Change::Kind::Asset, .what = path});
        rest(3); // a window that opens is measured first
    }

    void frame(const Input& input) { editor->update(input); }

    static Input at(const Vec2& pixel) {
        return {.mouse = {.x = pixel.x, .y = pixel.y},
                .typing = {},
                .keyboard = {},
                .size = kSize,
                .seconds = 1.f / 60.f};
    }

    void rest(int frames = 1, const Vec2& pixel = kNowhere) {
        for (int i = 0; i < frames; ++i) {
            frame(at(pixel));
        }
    }

    void click(const Vec2& pixel) {
        rest(2, pixel); // ImGui knows what is under the pointer one frame later
        Input down = at(pixel);
        down.mouse.left = true;
        frame(down);
        rest(2, pixel);
    }

    void press(Key key) {
        Input input = at(kNowhere);
        input.keyboard.pressed.set(static_cast<size_t>(key));
        input.keyboard.held.set(static_cast<size_t>(key));
        frame(input);
        rest();
    }

    // With the button held from one place to the other.
    void drag(const Vec2& from, const Vec2& to) {
        rest(2, from);
        constexpr int kSteps = 10;
        for (int i = 0; i <= kSteps; ++i) {
            Input down = at(glm::mix(from, to, static_cast<float>(i) / kSteps));
            down.mouse.left = true;
            frame(down);
        }
        rest(kNotTwice, to);
    }

    void double_click(const Vec2& pixel) {
        click(pixel);
        click(pixel);
        rest(kNotTwice, pixel);
    }

    // As somebody who knows the shortcuts, or, with `text`, who fills a field.
    void type(std::initializer_list<Key> keys, const std::string& text = {}, const Vec2& pixel = kNowhere) {
        Input input = at(pixel);
        input.typing.text = text;
        for (const Key key : keys) {
            input.typing.keys.push_back({.key = key, .down = true});
        }
        frame(input);
        input.typing = {};
        for (const Key key : keys) {
            input.typing.keys.push_back({.key = key, .down = false});
        }
        frame(input);
        rest(2, pixel);
    }

    // Where the center of an entity is drawn.
    Vec2 pixel_of(std::string_view entity) const {
        const World& world = editor->document().world();
        const Vec3 position = world.registry.get<Transform>(world.find(entity)).position;
        const render::View& view = editor->frame().views.front();
        const Vec2 size = Vec2{view.rect.width, view.rect.height} * Vec2(kSize.width, kSize.height);
        const Vec4 clip = render::world_to_clip(view.camera, size.x / size.y) * Vec4(position, 1.f);
        REQUIRE(clip.w > 0.f);
        return {view.rect.x * static_cast<float>(kSize.width) + (clip.x / clip.w * 0.5f + 0.5f) * size.x,
                view.rect.y * static_cast<float>(kSize.height) + (0.5f - clip.y / clip.w * 0.5f) * size.y};
    }
};

} // namespace

TEST_CASE("editor: a click selects what is there, also what is only a mark, and the sky selects nothing") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, "scenes/sandbox.json");
    CHECK(desk.editor->selected().empty());
    for (const char* entity : {"crate_01", "crate_04", "door", "start_0"}) {
        CAPTURE(entity);
        desk.click(desk.pixel_of(entity));
        CHECK(desk.editor->selected() == entity);
    }
    desk.click({540.f, 40.f});
    CHECK(desk.editor->selected().empty());

    // The eye starts inside of the mark of the scene's camera, which would cross the whole picture.
    const auto marks = desk.editor->frame().lines.size();
    desk.editor->camera().move({0.f, 0.f, -3.f});
    desk.rest();
    CHECK(desk.editor->frame().lines.size() == marks + 12);

    CHECK(!desk.editor->select("nobody"));
    REQUIRE(desk.editor->select("crate_02"));
    // Looking at it puts it in the middle of the view.
    desk.press(Key::F);
    desk.rest();
    const Vec2 middle = desk.pixel_of("crate_02");
    const render::Rect rect = desk.editor->frame().views.front().rect;
    CHECK(middle.x == doctest::Approx((rect.x + rect.width / 2.f) * kSize.width).epsilon(0.01));
    CHECK(middle.y == doctest::Approx((rect.y + rect.height / 2.f) * kSize.height).epsilon(0.01));
}

TEST_CASE("editor: the list selects without clicking through to the scene, and the filter narrows it") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, "scenes/sandbox.json");
    desk.click({60.f, 111.f}); // the first of the list
    CHECK(desk.editor->selected() == "camera");
    // Typing in the filter is not a shortcut.
    const Vec3 before = desk.editor->camera().position;
    desk.click({60.f, 89.f});
    Input typing = Desk::at({60.f, 89.f});
    typing.typing.text = "DOOR_B";
    typing.keyboard.pressed.set(static_cast<size_t>(Key::F));
    desk.frame(typing);
    desk.rest(2, {60.f, 89.f});
    CHECK(desk.editor->camera().position == before);
    desk.click({60.f, 111.f});
    CHECK(desk.editor->selected() == "door_button");
}

TEST_CASE("editor: the right button flies, and only when it starts over the scene") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, "scenes/sandbox.json");
    const FlyCamera before = desk.editor->camera();
    const auto hold = [&](const Vec2& pixel) {
        desk.rest(2, pixel);
        Input input = Desk::at(pixel);
        input.mouse.right = true;
        input.keyboard.held.set(static_cast<size_t>(Key::W));
        input.keyboard.mouse_motion = {20.f, 0.f};
        for (int i = 0; i < 10; ++i) {
            desk.frame(input);
        }
    };
    hold({100.f, 300.f}); // the list
    CHECK(!desk.editor->flying());
    CHECK(desk.editor->camera().position == before.position);
    desk.rest();
    hold({600.f, 200.f});
    CHECK(desk.editor->flying());
    CHECK(desk.editor->camera().yaw < before.yaw);
    CHECK(glm::distance(desk.editor->camera().position, before.position) > 0.5f);
    desk.rest();
    CHECK(!desk.editor->flying());
    CHECK(!desk.editor->document().changed());
}

namespace {

// A copy of the assets that a scene needs, to write in.
struct Copy {
    TempDir dir;
    game::Folders folders{.assets = dir / "assets", .cooked = asset_folders().cooked};

    Copy() {
        for (const char* folder :
             {"scenes", "prefabs", "config", "materials", "models", "effects", "textures"}) {
            std::filesystem::create_directories(folders.assets / folder);
            std::filesystem::copy(asset_folders().assets / folder, folders.assets / folder,
                                  std::filesystem::copy_options::recursive |
                                      std::filesystem::copy_options::overwrite_existing);
        }
    }

    // Replaces the first `from` of a file.
    void change(const std::string& path, std::string_view from, std::string_view to) const {
        std::string text = must(read_text(folders.assets / path));
        const size_t at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        REQUIRE(write_text_atomic(folders.assets / path, text));
    }
};

constexpr const char* kSandbox = "scenes/sandbox.json";

} // namespace

TEST_CASE("editor: a scene written by somebody else appears, and what is selected stays selected") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Copy copy;
    Desk desk(*renderer, kSandbox, copy.folders);
    REQUIRE(desk.editor->select("crate_01"));
    const Vec2 before = desk.pixel_of("crate_01");
    copy.change(kSandbox, "[-2, 3, -3]", "[-2, 1, -3]");
    desk.hear(kSandbox);
    CHECK(desk.editor->selected() == "crate_01");
    CHECK(desk.pixel_of("crate_01").y > before.y + 20.f);
    CHECK(desk.editor->problems().empty());

    // Broken, it is told and the scene stays. Fixed, the message goes away.
    copy.change(kSandbox, "\"crate_01\": {", "\"crate_01\": {{");
    desk.hear(kSandbox);
    REQUIRE(desk.editor->problems().size() == 1);
    CHECK(desk.editor->problems().front().find("scenes/sandbox.json:") != std::string::npos);
    CHECK(desk.editor->selected() == "crate_01");
    copy.change(kSandbox, "\"crate_01\": {{", "\"crate_99\": {");
    desk.hear(kSandbox);
    CHECK(desk.editor->problems().empty());
    CHECK(desk.editor->selected().empty()); // it is gone

    // A prefab, and a model that is not there.
    copy.change("prefabs/crate.json", "models/crate.glb", "models/none.glb");
    desk.hear("prefabs/crate.json");
    CHECK(desk.editor->problems().size() == 1);
    copy.change("prefabs/crate.json", "models/none.glb", "models/axes.glb");
    desk.hear("prefabs/crate.json");
    CHECK(desk.editor->problems().empty());
}

TEST_CASE("editor: every field of every component can be edited without knowing the component") {
    const Schema schema = game::make_schema();
    for (const ComponentType& type : schema.components.types()) {
        CHECK(!type.fields.empty());
        for (const data::FieldType& field : type.fields) {
            CAPTURE(type.name);
            CAPTURE(field.name);
            CHECK(field.kind != data::Kind::Other);
            CHECK((field.kind == data::Kind::Choice) == !field.choices.empty());
        }
    }
}

namespace {

// Where the inspector has them for a crate, in kSize.
constexpr Vec2 kPositionX{997.f, 141.f};
constexpr Vec2 kPositionReset{1163.f, 141.f};
constexpr Vec2 kMass{1063.f, 283.f};

const json::Value* said(const Editor& editor, std::string_view entity, std::string_view component,
                        std::string_view field) {
    const json::Value* found = editor.document().scene().find("entities")->find(entity)->find(component);
    return found != nullptr ? found->find(field) : nullptr;
}

} // namespace

TEST_CASE("editor: the inspector changes a field, one drag is one undo, and a refused value says why") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Copy copy;
    Desk desk(*renderer, kSandbox, copy.folders);
    const std::string before = desk.editor->document().text();
    REQUIRE(desk.editor->select("crate_01"));
    desk.rest(3);
    const auto position = [&] {
        const World& world = desk.editor->document().world();
        return world.registry.get<Transform>(world.find("crate_01")).position;
    };

    desk.drag(kPositionX, kPositionX + Vec2{60.f, 0.f});
    CHECK(position().x > -1.5f);
    CHECK(position().y == 3.f);
    desk.drag(kPositionX, kPositionX + Vec2{60.f, 0.f});
    const float twice = position().x;
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(position().x > -2.f); // the second drag alone
    CHECK(position().x < twice);
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(desk.editor->document().text() == before);
    desk.type({Key::LeftCtrl, Key::Y});
    CHECK(position().x > -1.5f);

    desk.click(kPositionReset);
    CHECK(position() == Vec3(0.f));
    CHECK(said(*desk.editor, "crate_01", "transform", "position") == nullptr);

    // Typed. The scene then says only what differs from the prefab.
    desk.double_click(kMass);
    desk.type({}, "12.5", kMass);
    desk.type({Key::Enter}, "", kMass);
    REQUIRE(said(*desk.editor, "crate_01", "rigid_body", "mass") != nullptr);
    CHECK(said(*desk.editor, "crate_01", "rigid_body", "mass")->number == 12.5);
    CHECK(said(*desk.editor, "crate_01", "rigid_body", "friction") == nullptr);
    const std::string good = desk.editor->document().text();
    desk.double_click(kMass);
    desk.type({}, "-5", kMass);
    desk.type({Key::Enter}, "", kMass);
    CHECK(desk.editor->document().text() == good);
    CHECK(desk.editor->refusal().contains("mass"));

    desk.type({Key::LeftCtrl, Key::S});
    CHECK(!desk.editor->document().changed());
    CHECK(must(read_text(copy.folders.assets / kSandbox)) == good);
}

TEST_CASE("editor: the keyboard duplicates, erases and undoes what is selected") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, kSandbox);
    REQUIRE(desk.editor->select("crate_01"));
    desk.rest(3);
    const auto exists = [&](std::string_view name) {
        return desk.editor->document().world().find(name) != kNoEntity;
    };
    desk.type({Key::LeftCtrl, Key::D});
    CHECK(desk.editor->selected() == "crate_05");
    CHECK(exists("crate_05"));
    // What is selected goes away under the inspector, by both ways.
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(!exists("crate_05"));
    CHECK(desk.editor->selected().empty());
    REQUIRE(desk.editor->select("crate_01"));
    desk.type({Key::Delete});
    CHECK(!exists("crate_01"));
    CHECK(desk.editor->selected().empty());

    // A new name, in the field at the top. The selection goes with it.
    constexpr Vec2 kName{1000.f, 71.f};
    REQUIRE(desk.editor->select("crate_02"));
    desk.rest(3);
    desk.click(kName);
    desk.type({Key::LeftCtrl, Key::A}, "", kName);
    desk.type({}, "box", kName);
    desk.type({Key::Enter}, "", kName);
    CHECK(exists("box"));
    CHECK(!exists("crate_02"));
    CHECK(desk.editor->selected() == "box");

    // The button opens it, so the door stays.
    REQUIRE(desk.editor->select("door"));
    desk.type({Key::Delete});
    CHECK(exists("door"));
    CHECK(desk.editor->selected() == "door");
}

TEST_CASE("editor: dragging a handle moves along its axis, in steps, and is one undo") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, kSandbox);
    const std::string before = desk.editor->document().text();
    REQUIRE(desk.editor->select("walker"));
    desk.editor->look_at_selected();
    desk.rest(3);
    const auto now = [&] {
        const World& world = desk.editor->document().world();
        return world.registry.get<Transform>(world.find("walker"));
    };
    const Transform start = now();
    // The eye looks to -Z, so +X is to the right.
    const Vec2 arrow = desk.pixel_of("walker") + Vec2{60.f, 0.f};
    desk.drag(arrow, arrow + Vec2{150.f, 0.f});
    const float moved = now().position.x - start.position.x;
    CHECK(moved > 0.2f);
    CHECK(std::fmod(moved, kMoveStep) == doctest::Approx(0.f));
    CHECK(now().position.y == start.position.y);
    CHECK(now().position.z == start.position.z);
    CHECK(desk.editor->selected() == "walker"); // the drag was not a click in the scene
    CHECK(desk.editor->document().undo_label() == "walker: transform.position");
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(desk.editor->document().text() == before);

    desk.press(Key::R);
    CHECK(desk.editor->tool() == Tool::Scale);
    desk.drag(arrow, arrow + Vec2{60.f, 0.f});
    CHECK(now().scale.x > 1.2f);
    CHECK(now().scale.y == 1.f);
    CHECK(now().position == start.position);
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(desk.editor->document().text() == before);

    // The ring of Z, from the front. Only its nearer half is there: the upper one, as the eye looks down.
    desk.press(Key::E);
    CHECK(desk.editor->tool() == Tool::Turn);
    const Vec2 ring = desk.pixel_of("walker") + Vec2{0.f, -108.f};
    desk.drag(ring, ring + Vec2{90.f, 20.f});
    CHECK(std::abs(now().rotation.w) < 0.999f);
    CHECK(now().rotation.x == doctest::Approx(0.f));
    CHECK(now().rotation.y == doctest::Approx(0.f));
    CHECK(now().scale == start.scale);
    desk.type({Key::LeftCtrl, Key::Z});
    CHECK(desk.editor->document().text() == before);
}

TEST_CASE("editor: leaving asks first when there is something to save") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Copy copy;
    Desk desk(*renderer, kSandbox, copy.folders);
    REQUIRE(desk.editor->select("crate_01"));
    desk.rest(3);
    desk.drag(kPositionX, kPositionX + Vec2{60.f, 0.f});
    desk.editor->leave();
    desk.rest(3);
    CHECK(!desk.editor->left());
    // While the question is open, nothing behind it changes.
    const std::string text = desk.editor->document().text();
    desk.drag(kPositionX, kPositionX + Vec2{60.f, 0.f});
    desk.type({Key::LeftCtrl, Key::Z});
    const bool untouched = desk.editor->document().text() == text; // without the whole scene in the message
    CHECK(untouched);
    CHECK(!desk.editor->left());

    Desk clean(*renderer, kSandbox, copy.folders);
    clean.editor->leave();
    CHECK(clean.editor->left());
}

TEST_CASE("editor: what it looks like") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, "scenes/sandbox.json");
    REQUIRE(desk.editor->select("door"));
    desk.rest(3);
    check_reference("editor", must(renderer->capture(desk.editor->frame(), kSize)), renderer->gpu());
}
