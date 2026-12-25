#pragma once

// Which keys and buttons do what: assets/config/controls.json.

#include "core/error.h"
#include "data/reflect.h"
#include "input/devices.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace game {

struct KeyboardControls {
    std::vector<nr::input::Key> forward{nr::input::Key::W};
    std::vector<nr::input::Key> back{nr::input::Key::S};
    std::vector<nr::input::Key> left{nr::input::Key::A};
    std::vector<nr::input::Key> right{nr::input::Key::D};
    std::vector<nr::input::Key> jump{nr::input::Key::Space};
    std::vector<nr::input::Key> push{nr::input::Key::MouseLeft};
    std::vector<nr::input::Key> run{nr::input::Key::LeftShift};
    std::vector<nr::input::Key> pause{nr::input::Key::Escape};
    std::vector<nr::input::Key> menu_up{nr::input::Key::W, nr::input::Key::Up};
    std::vector<nr::input::Key> menu_down{nr::input::Key::S, nr::input::Key::Down};
    std::vector<nr::input::Key> menu_left{nr::input::Key::A, nr::input::Key::Left};
    std::vector<nr::input::Key> menu_right{nr::input::Key::D, nr::input::Key::Right};
    std::vector<nr::input::Key> menu_accept{nr::input::Key::Enter, nr::input::Key::Space};
    std::vector<nr::input::Key> menu_back{nr::input::Key::Escape, nr::input::Key::Backspace};
    float look_deg_per_pixel = 0.1f; // of mouse motion
};
NR_REFLECT(KeyboardControls, forward, back, left, right, jump, push, run, pause, menu_up, menu_down,
           menu_left, menu_right, menu_accept, menu_back, look_deg_per_pixel)

struct GamepadControls {
    nr::input::Stick move = nr::input::Stick::Left;
    nr::input::Stick look = nr::input::Stick::Right;
    std::vector<nr::input::Pad> jump{nr::input::Pad::South};
    std::vector<nr::input::Pad> push{nr::input::Pad::West};
    std::vector<nr::input::Pad> run{nr::input::Pad::East};
    std::vector<nr::input::Pad> pause{nr::input::Pad::Start};
    // Besides the stick that moves.
    std::vector<nr::input::Pad> menu_up{nr::input::Pad::DpadUp};
    std::vector<nr::input::Pad> menu_down{nr::input::Pad::DpadDown};
    std::vector<nr::input::Pad> menu_left{nr::input::Pad::DpadLeft};
    std::vector<nr::input::Pad> menu_right{nr::input::Pad::DpadRight};
    std::vector<nr::input::Pad> menu_accept{nr::input::Pad::South};
    std::vector<nr::input::Pad> menu_back{nr::input::Pad::East};
    float look_deg_per_second = 200.f; // with the stick all the way
    float dead_zone = 0.2f;            // of the sticks, 0..1
};
NR_REFLECT(GamepadControls, move, look, jump, push, run, pause, menu_up, menu_down, menu_left, menu_right,
           menu_accept, menu_back, look_deg_per_second, dead_zone)

nr::Result<void> nr_validate(const GamepadControls& controls);

struct Controls {
    int32_t version = 1;
    KeyboardControls keyboard;
    GamepadControls gamepad;
};
NR_REFLECT(Controls, version, keyboard, gamepad)

nr::Result<void> nr_validate(const Controls& controls);

// Where the file is, inside the assets folder.
inline constexpr std::string_view kControlsPath = "config/controls.json";

// What the file leaves out keeps the values above.
nr::Result<Controls> read_controls(std::string_view text, std::string_view source);
// The canonical text of the file, with every field. What near check compares it with.
nr::Result<std::string> format_controls(std::string_view text, std::string_view source);

} // namespace game
