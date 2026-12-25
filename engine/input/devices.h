#pragma once

// The state of keyboards, mice and gamepads as plain data. engine/platform fills it, games map it to actions,
// and tests write it by hand. The names of keys and buttons are the ones control files use.

#include "core/math.h"
#include "data/reflect.h"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nr::input {

// Keys by position, named after a US keyboard, so WASD is the same place on every layout. And the mouse
// buttons.
enum class Key : uint8_t {
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Digit0,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Digit5,
    Digit6,
    Digit7,
    Digit8,
    Digit9,
    Space,
    Enter,
    Escape,
    Tab,
    Backspace,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    LeftShift,
    RightShift,
    LeftCtrl,
    RightCtrl,
    LeftAlt,
    RightAlt,
    Up,
    Down,
    Left,
    Right,
    MouseLeft,
    MouseRight,
    MouseMiddle
};
NR_ENUM(Key, A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z, Digit0, Digit1,
        Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, Space, Enter, Escape, Tab, Backspace,
        Delete, Home, End, PageUp, PageDown, LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt,
        Up, Down, Left, Right, MouseLeft, MouseRight, MouseMiddle)

// Gamepad buttons by position: South is A on an Xbox controller and the cross on a PlayStation one.
enum class Pad : uint8_t {
    South,
    East,
    West,
    North,
    Back,
    Start,
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    LeftTrigger,
    RightTrigger
};
NR_ENUM(Pad, South, East, West, North, Back, Start, LeftStick, RightStick, LeftShoulder, RightShoulder,
        DpadUp, DpadDown, DpadLeft, DpadRight, LeftTrigger, RightTrigger)

enum class Stick : uint8_t { Left, Right };
NR_ENUM(Stick, Left, Right)

inline constexpr size_t kKeyCount = static_cast<size_t>(Key::MouseMiddle) + 1;
inline constexpr size_t kPadCount = static_cast<size_t>(Pad::RightTrigger) + 1;

// `held` is now; `pressed` is what went down since the last poll, even if it is up again.
struct Keyboard {
    std::bitset<kKeyCount> held;
    std::bitset<kKeyCount> pressed;
    Vec2 mouse_motion{0.f}; // since the last poll, in pixels, y down
};

struct Gamepad {
    uint32_t id = 0; // never 0, and new every time a gamepad is connected
    std::string name;
    std::bitset<kPadCount> held;
    std::bitset<kPadCount> pressed;
    Vec2 left_stick{0.f}; // -1..1, y up, without a dead zone
    Vec2 right_stick{0.f};
};

struct Devices {
    Keyboard keyboard; // all keyboards and mice together
    std::vector<Gamepad> gamepads;

    const Gamepad* find(uint32_t id) const;
};

// Zero inside the radius, then growing from zero to the edge, in the same direction. Never longer than 1.
Vec2 apply_dead_zone(const Vec2& stick, float radius);

} // namespace nr::input
