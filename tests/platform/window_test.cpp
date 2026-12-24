// SDL's offscreen video driver needs no display, so these run on CI and with the screen locked. Looking for
// gamepads takes 0.4 s, and input/devices_test.cpp covers them.

#include "platform/platform.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints std::string_view through it
#include <string>
#include <utility>

using namespace nr::platform;

namespace {

Platform offscreen() {
    nr::Result<Platform> platform = Platform::create({.video_driver = "offscreen", .gamepads = false});
    REQUIRE_MESSAGE(platform, (platform ? "" : platform.error().to_string()));
    return std::move(*platform);
}

} // namespace

TEST_CASE("platform: a window opens, resizes and closes") {
    Platform platform = offscreen();
    CHECK(platform.video_driver() == "offscreen");
    nr::Result<Window> window =
        Window::create(platform, {.title = "test", .size = {.width = 320, .height = 200}});
    REQUIRE_MESSAGE(window, (window ? "" : window.error().to_string()));
    CHECK(window->pixel_size() == Extent{.width = 320, .height = 200});
    CHECK_FALSE(window->minimized());
    CHECK(window->refresh_rate() >= 1.0);
    platform.poll();

    window->set_size({.width = 640, .height = 480});
    CHECK(window->pixel_size() == Extent{.width = 640, .height = 480});
    const Events events = platform.poll();
    CHECK(events.resized);
    CHECK_FALSE(events.quit);
    CHECK_FALSE(platform.poll().resized); // reported once

    // Moving keeps a single owner: only the last one destroys the window.
    Window moved = std::move(*window);
    CHECK(moved.pixel_size() == Extent{.width = 640, .height = 480});
}

TEST_CASE("platform: the video subsystem can start again after it is shut down") {
    for (int i = 0; i < 2; ++i) {
        Platform platform = offscreen();
        CHECK(Window::create(platform, {.size = {.width = 64, .height = 64}, .hidden = true}));
    }
}

TEST_CASE("platform: errors name the problem and what is accepted") {
    {
        Platform platform = offscreen();
        const nr::Result<Window> window = Window::create(platform, {.size = {.width = 0, .height = 10}});
        REQUIRE_FALSE(window);
        CHECK(window.error().message.find("1..16384") != std::string::npos);
    }
    const nr::Result<Platform> unknown = Platform::create({.video_driver = "no_such_driver"});
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().message.find("offscreen") != std::string::npos);
    // The bad choice is not remembered. Without a display the default may fail too, but for its own reason.
    const nr::Result<Platform> fallback = Platform::create({.gamepads = false});
    if (!fallback) {
        CHECK(fallback.error().message.find("no_such_driver") == std::string::npos);
    }
}
