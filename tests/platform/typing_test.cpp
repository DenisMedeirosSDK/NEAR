// What is typed, from SDL to a field of the tools' interface.

#include "input/devices.h"
#include "platform/platform.h"
#include "platform/virtual_keyboard.h"
#include "render/renderer.h"
#include "support/gpu.h"

#include <doctest/doctest.h>
#include <imgui.h>

#include <array>
#include <optional>
#include <string>
#include <utility>

using namespace nr::platform;
using nr::input::Key;

namespace {

Platform offscreen() {
    nr::Result<Platform> platform = Platform::create({.video_driver = "offscreen", .gamepads = false});
    REQUIRE_MESSAGE(platform, (platform ? "" : platform.error().to_string()));
    return std::move(*platform);
}

constexpr Extent kSize{.width = 320, .height = 180};

// A window with one field, which keeps the keyboard.
struct Form {
    Platform platform = offscreen();
    VirtualKeyboard keyboard{platform};
    nr::render::Renderer& renderer;
    std::array<char, 64> field{};
    nr::render::UiWants wants;

    explicit Form(nr::render::Renderer& to)
        : renderer(to) {}

    void frame() {
        const Events events = platform.poll();
        renderer.begin_ui({}, kSize, 1.f / 60.f, events.typing);
        ImGui::Begin("Form");
        ImGui::SetKeyboardFocusHere();
        ImGui::InputText("name", field.data(), field.size());
        ImGui::End();
        wants = renderer.ui_wants();
    }

    // Down and up, with Ctrl when asked, and the frames that ImGui needs to see each one.
    void press(Key key, Key with = Key::MouseLeft) {
        const bool ctrl = with != Key::MouseLeft;
        for (const bool down : {true, false}) {
            if (ctrl) {
                keyboard.set(with, down);
            }
            keyboard.set(key, down);
            for (int i = 0; i < 4; ++i) {
                frame();
            }
        }
    }

    void type(const std::string& text) {
        keyboard.type(text);
        frame();
        frame();
    }

    std::string value() const { return field.data(); }
};

} // namespace

TEST_CASE("typing: keys arrive in order, down and up, and text arrives composed") {
    Platform platform = offscreen();
    VirtualKeyboard keyboard(platform);
    keyboard.set(Key::LeftCtrl, true);
    keyboard.set(Key::Z, true);
    keyboard.set(Key::Z, false);
    keyboard.set(Key::Delete, true);
    keyboard.type("maçã");
    keyboard.type(" é");
    const Events events = platform.poll();
    REQUIRE(events.typing.keys.size() == 4);
    CHECK(events.typing.keys[0].key == Key::LeftCtrl);
    CHECK(events.typing.keys[1].key == Key::Z);
    CHECK(events.typing.keys[1].down);
    CHECK(events.typing.keys[2].key == Key::Z);
    CHECK(!events.typing.keys[2].down);
    CHECK(events.typing.keys[3].key == Key::Delete);
    CHECK(events.typing.text == "maçã é");
    const Events after = platform.poll();
    CHECK(after.typing.keys.empty());
    CHECK(after.typing.text.empty());
}

TEST_CASE("typing: the clipboard, the pointer's shape and text input of a window") {
    Platform platform = offscreen(); // whose clipboard is not the system's
    Platform::set_clipboard("[0, 1, 2]");
    CHECK(Platform::clipboard() == "[0, 1, 2]");
    Platform::set_clipboard("");
    CHECK(Platform::clipboard().empty());

    nr::Result<Window> window = Window::create(platform, {.size = {.width = 64, .height = 64}});
    REQUIRE(window);
    window->accept_text(true);
    window->accept_text(true);
    window->accept_text(false);
    for (int cursor = 0; cursor <= static_cast<int>(Cursor::NotAllowed); ++cursor) {
        platform.set_cursor(static_cast<Cursor>(cursor));
    }
}

TEST_CASE("typing: a field of the tools takes accents, erases, copies, cuts and pastes") {
    std::optional<nr::render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Form form(*renderer);
    for (int i = 0; i < 3; ++i) {
        form.frame();
    }
    CHECK(form.wants.text);
    form.type("maçã é");
    CHECK(form.value() == "maçã é");
    form.press(Key::Backspace);
    CHECK(form.value() == "maçã ");
    form.press(Key::Home);
    form.press(Key::Delete);
    CHECK(form.value() == "açã ");

    // Either Ctrl key does.
    form.press(Key::A, Key::LeftCtrl);
    form.press(Key::X, Key::RightCtrl);
    CHECK(form.value().empty());
    form.press(Key::V, Key::LeftCtrl);
    form.press(Key::V, Key::LeftCtrl);
    CHECK(form.value() == "açã açã ");
    // And once it is up, letters are letters.
    form.type("v");
    CHECK(form.value() == "açã açã v");
}
