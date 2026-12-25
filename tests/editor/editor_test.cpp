// The editor with a mouse and a keyboard made of code. It needs a GPU, for the interface.

#include "core/file.h"
#include "editor/document.h"
#include "editor/editor.h"
#include "game/sim/schema.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <filesystem>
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

constexpr platform::Extent kSize{.width = 960, .height = 540};
constexpr Vec2 kNowhere{-1.f, -1.f};

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

struct Desk {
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
        return {.mouse = {.x = pixel.x, .y = pixel.y}, .typing = {}, .keyboard = {}, .size = kSize};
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

    // Where the center of an entity is drawn.
    Vec2 pixel_of(std::string_view entity) const {
        const World& world = editor->document().world();
        const Vec3 position = world.registry.get<Transform>(world.find(entity)).position;
        const render::View& view = editor->frame().views.front();
        const Vec2 size = Vec2{view.rect.width, view.rect.height} * Vec2(kSize.width, kSize.height);
        const Vec4 clip = render::world_to_clip(view.camera, size.x / size.y) * Vec4(position, 1.f);
        REQUIRE(clip.w > 0.f);
        return {view.rect.x * static_cast<float>(kSize.width) + (clip.x / clip.w * 0.5f + 0.5f) * size.x,
                (0.5f - clip.y / clip.w * 0.5f) * size.y};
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
    desk.click({600.f, 4.f});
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
    CHECK(middle.x == doctest::Approx(250.f + 710.f / 2.f).epsilon(0.01));
    CHECK(middle.y == doctest::Approx(514.f / 2.f).epsilon(0.01));
}

TEST_CASE("editor: the list selects without clicking through to the scene, and the filter narrows it") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Desk desk(*renderer, "scenes/sandbox.json");
    desk.click({60.f, 54.f}); // the first of the list
    CHECK(desk.editor->selected() == "camera");
    // Typing in the filter is not a shortcut.
    const Vec3 before = desk.editor->camera().position;
    desk.click({60.f, 32.f});
    Input typing = Desk::at({60.f, 32.f});
    typing.typing.text = "DOOR_B";
    typing.keyboard.pressed.set(static_cast<size_t>(Key::F));
    desk.frame(typing);
    desk.rest(2, {60.f, 32.f});
    CHECK(desk.editor->camera().position == before);
    desk.click({60.f, 54.f});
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
