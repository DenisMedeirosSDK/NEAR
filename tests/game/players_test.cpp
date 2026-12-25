#include "core/file.h"
#include "game/input/players.h"
#include "game/sim/buttons.h"

#include <doctest/doctest.h>

#include <ostream>
#include <span>
#include <string>
#include <string_view>

using namespace nr::input;

namespace {

constexpr float kFrame = 1.f / 60.f;

void press(Keyboard& keyboard, Key key) {
    keyboard.held.set(static_cast<size_t>(key));
    keyboard.pressed.set(static_cast<size_t>(key));
}

void press(Gamepad& gamepad, Pad pad) {
    gamepad.held.set(static_cast<size_t>(pad));
    gamepad.pressed.set(static_cast<size_t>(pad));
}

void release_all(Devices& devices) {
    devices.keyboard = {};
    for (Gamepad& gamepad : devices.gamepads) {
        gamepad.held.reset();
        gamepad.pressed.reset();
    }
}

Gamepad gamepad(uint32_t id) {
    Gamepad made;
    made.id = id;
    made.name = "test";
    return made;
}

} // namespace

TEST_CASE("players: each device takes a slot when a button is pressed") {
    game::LocalPlayers players{game::Controls{}};
    Devices devices;
    devices.gamepads = {gamepad(7), gamepad(9)};
    players.update(devices, kFrame);
    CHECK(players.players().empty());
    CHECK(players.commands().empty());

    // Moving a stick is not enough.
    devices.gamepads[1].left_stick = {0.f, 1.f};
    players.update(devices, kFrame);
    CHECK(players.players().empty());

    press(devices.gamepads[1], Pad::South);
    players.update(devices, kFrame);
    release_all(devices);
    press(devices.keyboard, Key::Space);
    players.update(devices, kFrame);
    REQUIRE(players.players().size() == 2);
    CHECK(players.players()[0].device == 9);
    CHECK(players.players()[1].device == 0);
    CHECK(players.uses_mouse());

    // The press that joined does not make anyone jump, not even while the button stays down.
    for (int i = 0; i < 3; ++i) {
        const std::span<const nr::SlotCommand> commands = players.commands();
        REQUIRE(commands.size() == 2);
        CHECK(commands[0].slot == 0);
        CHECK(commands[1].slot == 1);
        CHECK(commands[0].command.buttons == 0);
        CHECK(commands[1].command.buttons == 0);
        devices.keyboard.pressed.reset();
        players.update(devices, kFrame);
    }
    CHECK(players.commands()[0].command.move_y == 127); // the first one's stick

    // Put somewhere else, a player looks where the start point does.
    players.look(1, 1.f);
    CHECK(nr::yaw_of(players.commands()[1].command) == doctest::Approx(1.f).epsilon(0.001));
    CHECK(players.commands()[0].command.yaw == 0);
}

TEST_CASE("players: a press between two ticks counts once") {
    game::LocalPlayers players{game::Controls{}};
    Devices devices;
    press(devices.keyboard, Key::Enter);
    players.update(devices, kFrame);
    release_all(devices);
    players.update(devices, kFrame);

    devices.keyboard.pressed.set(static_cast<size_t>(Key::Space)); // down and up within the frame
    players.update(devices, kFrame);
    devices.keyboard.pressed.reset();
    players.update(devices, kFrame);
    CHECK(players.commands()[0].command.buttons == game::kJump);
    CHECK(players.commands()[0].command.buttons == 0);
}

TEST_CASE("players: keys and mouse become movement and angles") {
    game::LocalPlayers players{game::Controls{}};
    Devices devices;
    press(devices.keyboard, Key::Enter);
    players.update(devices, kFrame);
    release_all(devices);
    press(devices.keyboard, Key::W);
    press(devices.keyboard, Key::D);
    press(devices.keyboard, Key::LeftShift);
    devices.keyboard.mouse_motion = {100.f, -50.f}; // right and up
    players.update(devices, kFrame);
    const nr::PlayerCommand command = players.commands()[0].command;
    CHECK(command.move_x == 90); // the diagonal is as long as a straight line
    CHECK(command.move_y == 90);
    CHECK(command.buttons == game::kRun);
    CHECK(nr::yaw_of(command) == doctest::Approx(nr::deg_to_rad(-10.f)).epsilon(0.001)); // clockwise
    CHECK(nr::pitch_of(command) == doctest::Approx(game::kStartPitch + nr::deg_to_rad(5.f)).epsilon(0.001));

    // While a tool window has the pointer, only the keys work.
    press(devices.keyboard, Key::MouseLeft);
    players.update(devices, kFrame, {.mouse_busy = true});
    const nr::PlayerCommand busy = players.commands()[0].command;
    CHECK(busy.yaw == command.yaw);
    CHECK((busy.buttons & game::kPush) == 0);
    CHECK(busy.move_y == 90);
}

TEST_CASE("players: losing a gamepad keeps the slot, and any free device takes it back") {
    game::LocalPlayers players{game::Controls{}};
    Devices devices;
    devices.gamepads = {gamepad(1), gamepad(2)};
    press(devices.gamepads[0], Pad::Start);
    players.update(devices, kFrame);
    release_all(devices);
    press(devices.gamepads[1], Pad::Start);
    players.update(devices, kFrame);
    release_all(devices);
    devices.gamepads[0].left_stick = {1.f, 0.f};
    devices.gamepads[0].right_stick = {-1.f, 0.f};
    players.update(devices, 0.1f);
    CHECK(players.commands()[0].command.move_x == 127);
    const int16_t yaw = players.commands()[0].command.yaw;
    CHECK(yaw > 0); // left

    devices.gamepads.erase(devices.gamepads.begin());
    players.update(devices, kFrame);
    REQUIRE(players.commands().size() == 2);
    CHECK_FALSE(players.players()[0].device);
    CHECK(players.commands()[0].command.move_x == 0);
    CHECK(players.commands()[0].command.yaw == yaw);

    // Reconnecting gives a new id.
    devices.gamepads.push_back(gamepad(3));
    press(devices.gamepads.back(), Pad::South);
    players.update(devices, kFrame);
    CHECK(players.players().size() == 2);
    CHECK(players.players()[0].device == 3);
}

TEST_CASE("players: at most four") {
    game::LocalPlayers players{game::Controls{}};
    Devices devices;
    for (uint32_t id = 1; id <= 6; ++id) {
        devices.gamepads.push_back(gamepad(id));
        press(devices.gamepads.back(), Pad::South);
    }
    players.update(devices, kFrame);
    CHECK(players.players().size() == game::kMaxLocalPlayers);
}

TEST_CASE("controls: the file is complete and mistakes are explained") {
    const std::string path = std::string(NEAR_SOURCE_DIR) + "/assets/" + std::string(game::kControlsPath);
    const nr::Result<std::string> text = nr::read_text(nr::path_from_utf8(path));
    REQUIRE(text);
    const nr::Result<std::string> canonical = game::format_controls(*text, path);
    REQUIRE_MESSAGE(canonical, (canonical ? "" : canonical.error().to_string()));
    CHECK(*canonical == *text);

    const auto message = [](std::string_view json) {
        const nr::Result<game::Controls> controls = game::read_controls(json, "controls.json");
        REQUIRE_FALSE(controls);
        return controls.error().message;
    };
    const std::string unknown = message(R"({"keyboard": {"jump": ["spacebar"]}})");
    CHECK(unknown.find("controls.json:1:") != std::string::npos);
    CHECK(unknown.find("space, enter") != std::string::npos);
    CHECK(message(R"({"gamepad": {"dead_zone": 1.5}})").find("0..0.9") != std::string::npos);
    CHECK(message(R"({"gamepad": {"look": "left"}})").find("same stick") != std::string::npos);
    CHECK(message(R"({"version": 2})").find("version 1") != std::string::npos);
}
