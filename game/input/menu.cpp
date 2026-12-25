#include "game/input/menu.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <utility>

namespace game {

namespace {

constexpr float kStickPressed = 0.6f;
constexpr float kStickReleased = 0.4f; // so that a hand that shakes does not press twice

template <class Control, size_t N>
bool any(const std::vector<Control>& controls, const std::bitset<N>& state) {
    return std::ranges::any_of(controls,
                               [&](Control control) { return state.test(static_cast<size_t>(control)); });
}

template <class Map, size_t N>
bool acts(const Map& map, const std::bitset<N>& pressed) {
    return any(map.jump, pressed) || any(map.push, pressed) || any(map.run, pressed) ||
           any(map.menu_accept, pressed);
}

template <class Map, size_t N>
MenuPress press_of(uint32_t device, const Map& map, const std::bitset<N>& pressed) {
    return {.device = device,
            .up = any(map.menu_up, pressed),
            .down = any(map.menu_down, pressed),
            .left = any(map.menu_left, pressed),
            .right = any(map.menu_right, pressed),
            .accept = any(map.menu_accept, pressed),
            .back = any(map.menu_back, pressed),
            .pause = any(map.pause, pressed)};
}

float side(float now, float before) {
    const float limit =
        before != 0.f && std::signbit(now) == std::signbit(before) ? kStickReleased : kStickPressed;
    return std::abs(now) < limit ? 0.f : std::copysign(1.f, now);
}

bool something(const MenuPress& press) {
    return press.up || press.down || press.left || press.right || press.accept || press.back || press.pause ||
           press.joins;
}

} // namespace

bool joins(const Controls& controls, const nr::input::Keyboard& keyboard) {
    return acts(controls.keyboard, keyboard.pressed);
}

bool joins(const Controls& controls, const nr::input::Gamepad& gamepad) {
    return acts(controls.gamepad, gamepad.pressed) || any(controls.gamepad.pause, gamepad.pressed);
}

std::span<const MenuPress> MenuReader::read(const Controls& controls, const nr::input::Devices& devices) {
    presses_.clear();
    MenuPress keyboard = press_of(0, controls.keyboard, devices.keyboard.pressed);
    keyboard.joins = joins(controls, devices.keyboard);
    if (something(keyboard)) {
        presses_.push_back(keyboard);
    }
    for (const nr::input::Gamepad& gamepad : devices.gamepads) {
        MenuPress press = press_of(gamepad.id, controls.gamepad, gamepad.pressed);
        press.joins = joins(controls, gamepad);
        const nr::Vec2 stick =
            controls.gamepad.move == nr::input::Stick::Left ? gamepad.left_stick : gamepad.right_stick;
        nr::Vec2& before = sticks_[gamepad.id];
        const nr::Vec2 now{side(stick.x, before.x), side(stick.y, before.y)};
        press.right |= now.x > 0.f && before.x <= 0.f;
        press.left |= now.x < 0.f && before.x >= 0.f;
        press.up |= now.y > 0.f && before.y <= 0.f;
        press.down |= now.y < 0.f && before.y >= 0.f;
        before = now;
        if (something(press)) {
            presses_.push_back(press);
        }
    }
    return presses_;
}

} // namespace game
