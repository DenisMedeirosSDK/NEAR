#include "input/devices.h"
#include "platform/platform.h"
#include "platform/virtual_gamepad.h"

#include <doctest/doctest.h>

#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

using namespace nr::input;
using nr::platform::Platform;
using nr::platform::VirtualGamepad;

namespace {

Platform offscreen() {
    nr::Result<Platform> platform = Platform::create({.video_driver = "offscreen"});
    REQUIRE_MESSAGE(platform, (platform ? "" : platform.error().to_string()));
    return std::move(*platform);
}

std::unique_ptr<VirtualGamepad> connect(Platform& platform, const std::string& name) {
    nr::Result<VirtualGamepad> gamepad = VirtualGamepad::create(platform, name);
    REQUIRE_MESSAGE(gamepad, (gamepad ? "" : gamepad.error().to_string()));
    return std::make_unique<VirtualGamepad>(std::move(*gamepad));
}

// This machine may have real gamepads connected.
const Gamepad* named(const Platform& platform, std::string_view name) {
    for (const Gamepad& gamepad : platform.devices().gamepads) {
        if (gamepad.name == name) {
            return &gamepad;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("input: the dead zone is round and leaves no step at its edge") {
    CHECK(apply_dead_zone({0.1f, -0.1f}, 0.2f) == nr::Vec2(0.f));
    CHECK(glm::length(apply_dead_zone({0.21f, 0.f}, 0.2f)) < 0.02f);
    CHECK(apply_dead_zone({1.f, 0.f}, 0.2f).x == doctest::Approx(1.f));
    CHECK(glm::length(apply_dead_zone({1.f, 1.f}, 0.2f)) == doctest::Approx(1.f));
    CHECK(apply_dead_zone({0.f, 0.f}, 0.f) == nr::Vec2(0.f));
}

TEST_CASE("input: gamepads arrive, are read and leave") {
    Platform platform = offscreen();
    std::unique_ptr<VirtualGamepad> first = connect(platform, "near first");
    std::unique_ptr<VirtualGamepad> second = connect(platform, "near second");
    platform.poll();
    REQUIRE(named(platform, "near first") != nullptr);
    REQUIRE(named(platform, "near second") != nullptr);
    CHECK(named(platform, "near first")->id != named(platform, "near second")->id);
    CHECK(named(platform, "near first")->held.none());

    first->set(Pad::South, true);
    first->set(Pad::RightTrigger, true);
    first->set_stick(Stick::Left, {0.5f, 1.f});
    platform.poll();
    const Gamepad* gamepad = named(platform, "near first");
    REQUIRE(gamepad != nullptr);
    CHECK(gamepad->held.test(static_cast<size_t>(Pad::South)));
    CHECK(gamepad->pressed.test(static_cast<size_t>(Pad::South)));
    CHECK(gamepad->pressed.test(static_cast<size_t>(Pad::RightTrigger)));
    CHECK(gamepad->held.count() == 2);
    CHECK(gamepad->left_stick.x == doctest::Approx(0.5f).epsilon(0.001));
    CHECK(gamepad->left_stick.y == doctest::Approx(1.f).epsilon(0.001));
    CHECK(named(platform, "near second")->held.none());

    platform.poll();
    CHECK(named(platform, "near first")->held.count() == 2);
    CHECK(named(platform, "near first")->pressed.none()); // reported once

    // The other one stays when the first is pulled out.
    first.reset();
    platform.poll();
    CHECK(named(platform, "near first") == nullptr);
    REQUIRE(named(platform, "near second") != nullptr);
    second->set(Pad::Start, true);
    platform.poll();
    CHECK(named(platform, "near second")->pressed.test(static_cast<size_t>(Pad::Start)));
}
