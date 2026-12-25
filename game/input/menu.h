#pragma once

// What people press while a menu is on the screen, from any device, also one that nobody plays with yet.

#include "game/input/controls.h"
#include "input/devices.h"

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace game {

// What went down in this frame.
struct MenuPress {
    uint32_t device = 0; // as in LocalPlayer
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool accept = false;
    bool back = false;
    bool pause = false;
    bool joins = false; // what makes a free device take a slot
};

// The press of this button takes a slot for the device.
bool joins(const Controls& controls, const nr::input::Keyboard& keyboard);
bool joins(const Controls& controls, const nr::input::Gamepad& gamepad);

class MenuReader {
public:
    // Once per frame, also without a menu, to know when a stick moves. Only the devices where something went
    // down.
    std::span<const MenuPress> read(const Controls& controls, const nr::input::Devices& devices);

private:
    std::unordered_map<uint32_t, nr::Vec2> sticks_; // -1, 0 or 1 on each axis, by gamepad
    std::vector<MenuPress> presses_;
};

} // namespace game
